/**
 * C++ SDK v2 <-> Node.js v2 真实 Socket 互操作集成测试：
 * 在存在 MSVC 的 Windows 环境下，实时编译 sdk/cpp/mixrauth.cpp + fixtures/sdk_e2e.cpp，
 * 针对真实监听的 MixrAuth Fastify 服务器验证 Windows CNG ECDSA P-256 验签、IPv4/IPv6、
 * 按应用签名密钥重置、程序指纹自动上报拦截、解绑扣时、云函数、资源内存下载全链路。
 */
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import { execFile, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { after, describe, it } from 'node:test';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';

const execFileAsync = promisify(execFile);

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '..', '..', '..');
const sdkDir = path.join(repoRoot, 'sdk', 'cpp');
const fixtureCpp = path.resolve(__dirname, '..', 'fixtures', 'sdk_e2e.cpp');

function findVcvars64(): string | null {
  if (process.platform !== 'win32') return null;
  const candidates = [
    'C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat',
    'C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvars64.bat',
    'C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvars64.bat',
    'C:\\Program Files\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat',
  ];
  return candidates.find((p) => fs.existsSync(p)) ?? null;
}

const vcvars = findVcvars64();

describe('C++ SDK <-> 服务端真实 Socket 互操作测试', { skip: !vcvars }, async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mixrauth-cpp-'));
  process.env.DATA_DIR = tmpDir;
  process.env.LOG_LEVEL = 'silent';

  const { db } = await import('../../src/db/index.js');
  const { migrate } = await import('../../src/db/schema.js');
  const { buildApp } = await import('../../src/app.js');
  const { generateAppSignKeyPair } = await import('../../src/crypto/index.js');
  const { putResource } = await import('../../src/modules/apps/resources.js');
  const { closeFunctionPool } = await import('../../src/worker/function-pool.js');

  migrate();
  const app = await buildApp({ logger: false });
  await app.listen({ host: '127.0.0.1', port: 0 });
  const addr = app.server.address();
  assert.ok(addr && typeof addr !== 'string');
  const port = addr.port;
  const baseUrl = `http://127.0.0.1:${port}`;

  // 同时额外监听 IPv6 [::1] 测试 IPv6 URL 解析
  const appV6 = await buildApp({ logger: false });
  let baseUrlV6: string | null = null;
  try {
    await appV6.listen({ host: '::1', port: 0 });
    const a6 = appV6.server.address();
    if (a6 && typeof a6 !== 'string') baseUrlV6 = `http://[::1]:${a6.port}`;
  } catch {
    baseUrlV6 = null;
  }

  const exePath = path.join(tmpDir, 'sdk_e2e.exe');

  after(async () => {
    await app.close();
    await appV6.close();
    await closeFunctionPool();
    try {
      db.close();
    } catch {
      /* ignore */
    }
    fs.rmSync(tmpDir, { recursive: true, force: true });
  });

  it('编译 C++ SDK 测试驱动（/std:c++17 /W4 /WX）并跑通全功能、IPv6、密钥重置与自动指纹拦截', async () => {
    // 编译测试驱动（通过临时 .cmd 避免 cmd.exe /c 引号剥离）
    const buildBat = path.join(tmpDir, 'build.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\ncl /nologo /std:c++17 /EHsc /utf-8 /W4 /WX /I"${sdkDir}" "${fixtureCpp}" "${path.join(sdkDir, 'mixrauth.cpp')}" /Fe:"${exePath}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `MSVC compile failed:\n${comp.stdout}\n${comp.stderr}`);
    // 确认纯 C ECDSA P-256 验签已彻底摆脱外部 BCryptVerifySignature / BCryptImportKeyPair 导入
    const exeBytes = fs.readFileSync(exePath);
    assert.equal(exeBytes.includes('BCryptVerifySignature'), false, '不应导入 BCryptVerifySignature');
    assert.equal(exeBytes.includes('BCryptImportKeyPair'), false, '不应导入 BCryptImportKeyPair');

    // 通过安装接口初始化并获得 demo 公钥与卡密
    const fin = await app.inject({
      method: 'POST',
      url: '/install/api/finish',
      payload: {
        username: 'admin',
        password: 'AdminPassword123',
        seed_demo: true,
      },
    });
    assert.equal(fin.statusCode, 200, fin.body);
    const { token: adminToken, demo } = fin.json().data;

    // 1. 全功能真实 Socket 测试（IPv4）
    const outFull = (await execFileAsync(exePath, [baseUrl, 'demo', demo.sign_pub, demo.demo_card, 'full'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outFull, /FULL_E2E_OK/);

    // 2. 错误公钥拦截（返回 ERR_SIGNATURE）
    const bogusPub = generateAppSignKeyPair().sign_pub;
    const outBad = (await execFileAsync(exePath, [baseUrl, 'demo', bogusPub, demo.demo_card, 'bad_sig'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outBad, /BAD_SIG_OK/);

    // 3. IPv6 [::1] 连接与验签
    if (baseUrlV6) {
      const outV6 = (await execFileAsync(exePath, [baseUrlV6, 'demo', demo.sign_pub, demo.demo_card, 'ping'], {
        encoding: 'utf8',
      })).stdout;
      assert.match(outV6, /PING_OK/);
    }

    // 4. 按应用独立签名密钥一键重置（重置后旧公钥拒绝、新公钥通过）
    const rst = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/sign-key/reset',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'AdminPassword123' },
    });
    assert.equal(rst.statusCode, 200);
    const nextPub = rst.json().data.sign_pub;
    assert.ok(nextPub && nextPub !== demo.sign_pub);

    // 新公钥验签通过
    const outNewPub = (await execFileAsync(exePath, [baseUrl, 'demo', nextPub, demo.demo_card, 'ping'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outNewPub, /PING_OK/);

    // 旧公钥必须拒绝
    const outOldReject = (await execFileAsync(exePath, [baseUrl, 'demo', demo.sign_pub, demo.demo_card, 'bad_sig'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outOldReject, /BAD_SIG_OK/);

    // 5. 程序指纹自动上报与服务端强制拦截（无需客户端传额外开关，mixrauth_init 默认自动上报自身 EXE 的 SHA-256）
    const enRes = await app.inject({
      method: 'PUT',
      url: '/console/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { integrity_mode: 'enforce' },
    });
    assert.equal(enRes.statusCode, 200);

    // 登记一条不匹配的假指纹 -> 强制拦截必须返回 MIXRAUTH_INTEGRITY_FAILED (1027)
    const fakeHashRes = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: '0'.repeat(64), version: '1.0.0', note: 'mismatch' },
    });
    assert.equal(fakeHashRes.statusCode, 200);
    const outIntReject = (await execFileAsync(exePath, [baseUrl, 'demo', nextPub, demo.demo_card, 'integrity_reject'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outIntReject, /INTEGRITY_REJECT_OK/);

    // 登记 sdk_e2e.exe 真实 SHA-256 -> 无需改动任何客户端代码直接验签登录通过
    const realSha256 = crypto.createHash('sha256').update(fs.readFileSync(exePath)).digest('hex');
    const realHashRes = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: realSha256, version: '1.0.0', note: 'sdk_e2e' },
    });
    assert.equal(realHashRes.statusCode, 200);
    const outIntOk = (await execFileAsync(exePath, [baseUrl, 'demo', nextPub, demo.demo_card, 'integrity_ok'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outIntOk, /INTEGRITY_PASS_OK/);

    // 6. 二审专项回归：H1 重登并发竞态、H2 重定向、H3 非心跳即时清会话、H4 断网毫秒级取消、H5 临时文件并发零冲突、M1-M5 与 L3
    // 先把指纹校验关回 off 以便后续测试独立执行
    const offRes = await app.inject({
      method: 'PUT',
      url: '/console/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { integrity_mode: 'off' },
    });
    assert.equal(offRes.statusCode, 200);

    // 写入 0 字节资源（M3）：验证服务端签发 size=0 令牌时 SDK 既能正常下载 0 字节文件，又会严格以 0 字节封顶
    putResource('demo', {
      name: 'empty.dat',
      filename: 'empty.dat',
      contentType: 'application/octet-stream',
      data: Buffer.alloc(0),
    });

    // 获取 demo_card 的 ID 供后台加点/踢下线辅助端点使用
    const cardListRes = await app.inject({
      method: 'GET',
      url: `/console/api/cards?app_id=demo&q=${encodeURIComponent(demo.demo_card)}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(cardListRes.statusCode, 200);
    const demoCardId = cardListRes.json().data.items[0].id as number;

    // 搭建本地辅助 HTTP 服务：提供 302 重定向、1800 字符超长预签名 URL、延迟心跳代理、挂起心跳代理、以及触发加点/踢人的控制钩子
    const samplePayload = Buffer.from('MixrAuth-v2-audit-redirect-and-long-url-payload-' + 'Z'.repeat(2048));
    const sampleSha256 = crypto.createHash('sha256').update(samplePayload).digest('hex');
    const longQuery = 'sig=' + 'a'.repeat(1600) + '&exp=9999999999';
    let delayFirstHb = true;
    const stalledSockets = new Set<import('node:net').Socket>();

    const forwardToReal = async (req: http.IncomingMessage, res: http.ServerResponse) => {
      const chunks: Buffer[] = [];
      for await (const ch of req) chunks.push(Buffer.from(ch));
      const body = Buffer.concat(chunks);
      const headers: Record<string, string> = {};
      for (const [k, v] of Object.entries(req.headers)) {
        if (typeof v === 'string' && k.toLowerCase() !== 'host' && k.toLowerCase() !== 'content-length') {
          headers[k] = v;
        }
      }
      const upstream = await fetch(`${baseUrl}${req.url}`, {
        method: req.method,
        headers,
        body: req.method === 'POST' ? body : undefined,
      });
      const outBuf = Buffer.from(await upstream.arrayBuffer());
      const outHeaders: Record<string, string> = {};
      upstream.headers.forEach((v, k) => {
        if (k.toLowerCase() !== 'transfer-encoding' && k.toLowerCase() !== 'content-encoding') outHeaders[k] = v;
      });
      res.writeHead(upstream.status, outHeaders);
      res.end(outBuf);
    };

    const auxSrv = http.createServer(async (req, res) => {
      const urlPath = req.url ?? '/';
      if (urlPath === '/redir-file') {
        res.writeHead(302, { Location: `/real-file?${longQuery}` });
        res.end();
        return;
      }
      if (urlPath.startsWith('/real-file')) {
        res.writeHead(200, {
          'Content-Type': 'application/octet-stream',
          'Content-Length': String(samplePayload.length),
          'X-Content-SHA256': sampleSha256,
        });
        res.end(samplePayload);
        return;
      }
      if (urlPath === '/ctl/add-pts') {
        await app.inject({
          method: 'POST',
          url: '/console/api/cards/batch',
          headers: { authorization: `Bearer ${adminToken}` },
          payload: { ids: [demoCardId], action: 'add_points', delta_points: 50 },
        });
        res.writeHead(200, { 'Content-Type': 'text/plain' });
        res.end('ok');
        return;
      }
      if (urlPath === '/ctl/kick') {
        // 用后端解绑/踢出当前会话（模拟管理员踢人）
        const sessRes = await app.inject({
          method: 'GET',
          url: '/console/api/sessions?app_id=demo',
          headers: { authorization: `Bearer ${adminToken}` },
        });
        const items = sessRes.json().data.items as Array<{ token_hash: string }>;
        for (const s of items) {
          await app.inject({
            method: 'POST',
            url: `/console/api/sessions/${encodeURIComponent(s.token_hash)}/kick`,
            headers: { authorization: `Bearer ${adminToken}` },
          });
        }
        res.writeHead(200, { 'Content-Type': 'text/plain' });
        res.end('ok');
        return;
      }
      if (urlPath.startsWith('/api/v1/resource/')) {
        // 故意对 size=0 的资源令牌返回 32 字节响应体，验证 SDK 在流式阶段严格执行 max_bytes=0 封顶
        res.writeHead(200, { 'Content-Type': 'application/octet-stream' });
        res.end(Buffer.alloc(32, 0x41));
        return;
      }
      if (urlPath === '/api/v1/heartbeat' && delayFirstHb) {
        delayFirstHb = false;
        await new Promise((r) => setTimeout(r, 700));
      }
      await forwardToReal(req, res);
    });

    const hangSrv = http.createServer(async (req, res) => {
      if (req.url === '/api/v1/heartbeat') {
        stalledSockets.add(req.socket);
        req.socket.on('close', () => stalledSockets.delete(req.socket));
        return; /* 故意挂起永不返回，测试异步 WinHTTP 毫秒级取消 */
      }
      await forwardToReal(req, res);
    });

    await new Promise<void>((r) => auxSrv.listen(0, '127.0.0.1', r));
    await new Promise<void>((r) => hangSrv.listen(0, '127.0.0.1', r));
    const auxPort = (auxSrv.address() as import('node:net').AddressInfo).port;
    const hangPort = (hangSrv.address() as import('node:net').AddressInfo).port;
    const auxUrl = `http://127.0.0.1:${auxPort}`;
    const hangUrl = `http://127.0.0.1:${hangPort}`;

    try {
      const outDl = (
        await execFileAsync(
          exePath,
          [
            baseUrl,
            'demo',
            nextPub,
            demo.demo_card,
            'audit_v2_dl',
            `HTTP://127.0.0.1:${auxPort}/redir-file`,
            `HTTP://127.0.0.1:${auxPort}/real-file?${longQuery}`,
          ],
          { encoding: 'utf8' },
        )
      ).stdout;
      assert.match(outDl, /AUDIT_V2_DL_OK/);

      const outHb = (
        await execFileAsync(
          exePath,
          [
            auxUrl,
            'demo',
            nextPub,
            demo.demo_card,
            'audit_v2_hb',
            hangUrl,
            `${auxUrl}/ctl/kick`,
            `${auxUrl}/ctl/add-pts`,
          ],
          { encoding: 'utf8' },
        )
      ).stdout;
      assert.match(outHb, /AUDIT_V2_HB_OK/);

      // 7. 纯 C ECDSA P-256 签名篡改与边界值拦截测试（比特翻转 / r=0 / s=0 / r=n / s=n）
      const p256N = Buffer.from('FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551', 'hex');
      const one32 = Buffer.concat([Buffer.alloc(31, 0), Buffer.from([1])]);
      const tamperCases: Array<(origSig: Buffer) => Buffer> = [
        (orig) => {
          const b = Buffer.from(orig);
          b[0] ^= 0x01;
          return b;
        },
        () => Buffer.alloc(64, 0),
        () => Buffer.concat([p256N, one32]),
        () => Buffer.concat([one32, p256N]),
      ];
      let tamperIdx = 0;
      const badSigSrv = http.createServer(async (req, res) => {
        const chunks: Buffer[] = [];
        for await (const ch of req) chunks.push(Buffer.from(ch));
        const headers: Record<string, string> = {};
        for (const [k, v] of Object.entries(req.headers)) {
          if (typeof v === 'string' && k.toLowerCase() !== 'host' && k.toLowerCase() !== 'content-length') {
            headers[k] = v;
          }
        }
        const upstream = await fetch(`${baseUrl}${req.url}`, {
          method: req.method,
          headers,
          body: req.method === 'POST' ? Buffer.concat(chunks) : undefined,
        });
        const outBuf = Buffer.from(await upstream.arrayBuffer());
        const outHeaders: Record<string, string> = {};
        upstream.headers.forEach((v, k) => {
          if (k.toLowerCase() !== 'transfer-encoding' && k.toLowerCase() !== 'content-encoding') outHeaders[k] = v;
        });
        const origSig = Buffer.from(outHeaders['x-sig'] ?? '', 'base64');
        const mutated = tamperCases[tamperIdx % tamperCases.length](origSig);
        outHeaders['x-sig'] = mutated.toString('base64');
        res.writeHead(upstream.status, outHeaders);
        res.end(outBuf);
      });
      await new Promise<void>((r) => badSigSrv.listen(0, '127.0.0.1', r));
      const badSigPort = (badSigSrv.address() as import('node:net').AddressInfo).port;
      try {
        for (tamperIdx = 0; tamperIdx < tamperCases.length; ++tamperIdx) {
          const outBad = (
            await execFileAsync(
              exePath,
              [`http://127.0.0.1:${badSigPort}`, 'demo', nextPub, demo.demo_card, 'expect_sig_err'],
              { encoding: 'utf8' },
            )
          ).stdout;
          assert.match(outBad, /SIG_REJECT_OK/);
        }
      } finally {
        await new Promise<void>((r) => badSigSrv.close(() => r()));
      }
    } finally {
      for (const s of stalledSockets) s.destroy();
      await Promise.all([
        new Promise<void>((r) => auxSrv.close(() => r())),
        new Promise<void>((r) => hangSrv.close(() => r())),
      ]);
    }
  });
});
