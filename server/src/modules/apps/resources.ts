/**
 * 资源文件分发（内容寻址落盘 data/blobs/<sha256> + 短时下载令牌流式传输）。
 */
import fs from 'node:fs';
import path from 'node:path';
import { config } from '../../config.js';
import { all, one, run } from '../../db/index.js';
import type { ResourceRow } from '../../db/types.js';
import { md5Hex, randomToken, sha256Hex } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';

const DOWNLOAD_TOKEN_TTL_MS = 5 * 60_000;
const MAX_TOKENS = 20_000;
const downloadTokens = new Map<string, { resourceId: number; appId: string; expires: number }>();

function ensureBlobsDir(): void {
  fs.mkdirSync(config.blobsDir, { recursive: true });
}

export function blobPath(sha256: string): string {
  return path.join(config.blobsDir, sha256);
}

export function putResource(
  appId: string,
  input: {
    name: string;
    filename: string;
    contentType?: string;
    data: Buffer;
    remark?: string;
    enabled?: boolean;
    trialVisible?: boolean;
  },
): ResourceRow {
  const maxBytes = config.resourceMaxMb * 1024 * 1024;
  if (input.data.length > maxBytes) {
    throw new ApiError(E.BAD_REQUEST, `文件大小超过上限（最大 ${config.resourceMaxMb} MB）`);
  }
  const sha = sha256Hex(input.data);
  const md5 = md5Hex(input.data);
  ensureBlobsDir();
  const target = blobPath(sha);
  if (!fs.existsSync(target)) {
    const tmp = `${target}.${process.pid}.${Date.now()}.tmp`;
    fs.writeFileSync(tmp, input.data);
    try {
      fs.renameSync(tmp, target);
    } catch {
      try {
        fs.unlinkSync(tmp);
      } catch {
        /* ignore */
      }
      if (!fs.existsSync(target)) throw new Error('资源文件落盘失败');
    }
  }
  const now = Date.now();
  const safeFilename = path.basename(input.filename || input.name).slice(0, 128) || input.name;
  const contentType = (input.contentType || 'application/octet-stream').replace(/[\r\n]/g, '').slice(0, 128);
  const enabled = input.enabled === false ? 0 : 1;
  const trialVisible = input.trialVisible ? 1 : 0;
  run(
    `INSERT INTO resources (app_id, name, filename, size, md5, content_type, enabled, trial_visible, remark, blob_sha256, created_at, updated_at)
     VALUES (?,?,?,?,?,?,?,?,?,?,?,?)
     ON CONFLICT(app_id, name) DO UPDATE SET
       filename = excluded.filename,
       size = excluded.size,
       md5 = excluded.md5,
       content_type = excluded.content_type,
       enabled = excluded.enabled,
       trial_visible = excluded.trial_visible,
       remark = excluded.remark,
       blob_sha256 = excluded.blob_sha256,
       updated_at = excluded.updated_at`,
    appId,
    input.name,
    safeFilename,
    input.data.length,
    md5,
    contentType,
    enabled,
    trialVisible,
    input.remark ?? '',
    sha,
    now,
    now,
  );
  return one<ResourceRow>('SELECT * FROM resources WHERE app_id = ? AND name = ?', appId, input.name)!;
}

export function listResources(appId: string, onlyEnabled = false, forTrial = false): ResourceRow[] {
  return all<ResourceRow>(
    `SELECT * FROM resources WHERE app_id = ?${onlyEnabled ? ' AND enabled = 1' : ''}${forTrial ? ' AND trial_visible = 1' : ''} ORDER BY id DESC`,
    appId,
  );
}

export function getResourceByName(appId: string, name: string): ResourceRow | undefined {
  return one<ResourceRow>('SELECT * FROM resources WHERE app_id = ? AND name = ?', appId, name);
}

export function getResourceById(id: number): ResourceRow | undefined {
  return one<ResourceRow>('SELECT * FROM resources WHERE id = ?', id);
}

export function updateResourceMeta(
  id: number,
  patch: { enabled?: boolean; trial_visible?: boolean; remark?: string; filename?: string },
): ResourceRow {
  const row = getResourceById(id);
  if (!row) throw new ApiError(E.RESOURCE_NOT_FOUND, '资源不存在', undefined, 404);
  run(
    'UPDATE resources SET enabled = ?, trial_visible = ?, remark = ?, filename = ?, updated_at = ? WHERE id = ?',
    patch.enabled === undefined ? row.enabled : patch.enabled ? 1 : 0,
    patch.trial_visible === undefined ? row.trial_visible : patch.trial_visible ? 1 : 0,
    patch.remark === undefined ? row.remark : patch.remark,
    patch.filename === undefined ? row.filename : path.basename(patch.filename).slice(0, 128),
    Date.now(),
    id,
  );
  return getResourceById(id)!;
}

export function deleteResource(id: number): ResourceRow {
  const row = getResourceById(id);
  if (!row) throw new ApiError(E.RESOURCE_NOT_FOUND, '资源不存在', undefined, 404);
  run('DELETE FROM resources WHERE id = ?', id);
  return row;
}

export function issueDownloadToken(resource: ResourceRow): { token: string; expiresIn: number } {
  const now = Date.now();
  if (downloadTokens.size >= MAX_TOKENS) {
    for (const [k, v] of downloadTokens) if (v.expires <= now) downloadTokens.delete(k);
    if (downloadTokens.size >= MAX_TOKENS) downloadTokens.delete(downloadTokens.keys().next().value as string);
  }
  const token = randomToken(24);
  downloadTokens.set(token, { resourceId: resource.id, appId: resource.app_id, expires: now + DOWNLOAD_TOKEN_TTL_MS });
  return { token, expiresIn: Math.floor(DOWNLOAD_TOKEN_TTL_MS / 1000) };
}

export function resolveDownloadToken(token: string): ResourceRow | null {
  const entry = downloadTokens.get(token);
  if (!entry) return null;
  // 下载令牌单次消费，防止跨 IP 复用或泄露分享
  downloadTokens.delete(token);
  if (entry.expires <= Date.now()) {
    return null;
  }
  const row = getResourceById(entry.resourceId);
  if (!row || !row.enabled || row.app_id !== entry.appId) return null;
  if (!fs.existsSync(blobPath(row.blob_sha256))) return null;
  return row;
}

export function sweepResourceBlobs(): number {
  if (!fs.existsSync(config.blobsDir)) return 0;
  const used = new Set(all<{ blob_sha256: string }>('SELECT DISTINCT blob_sha256 FROM resources').map((r) => r.blob_sha256));
  const cutoff = Date.now() - 60_000;
  let removed = 0;
  for (const name of fs.readdirSync(config.blobsDir)) {
    if (used.has(name)) continue;
    const p = path.join(config.blobsDir, name);
    try {
      const st = fs.statSync(p);
      if (st.isFile() && st.mtimeMs < cutoff) {
        fs.unlinkSync(p);
        removed++;
      }
    } catch {
      /* ignore */
    }
  }
  return removed;
}
