/**
 * C++ SDK v2 <-> Node.js v2 真实 Socket 互操作集成测试：
 * 在存在 MSVC 的 Windows 环境下，实时编译 sdk/cpp/mixrauth.cpp + fixtures/sdk_e2e.cpp，
 * 针对真实监听的 MixrAuth Fastify 服务器验证 Windows CNG ECDSA P-256 验签、IPv4/IPv6、
 * 按应用密钥无停机轮换、解绑扣时、云函数、资源内存下载全链路。
 */
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import { execFile, spawnSync } from 'node:child_process';
import fs from 'node:fs';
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

  it('编译 C++ SDK 测试驱动（/std:c++17 /W4 /WX）并跑通全功能、IPv6、篡改拦截与密钥无停机轮换', async () => {
    // 编译测试驱动（通过临时 .cmd 避免 cmd.exe /c 引号剥离）
    const buildBat = path.join(tmpDir, 'build.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\ncl /nologo /std:c++17 /EHsc /utf-8 /W4 /WX /I"${sdkDir}" "${fixtureCpp}" "${path.join(sdkDir, 'mixrauth.cpp')}" /Fe:"${exePath}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `MSVC compile failed:\n${comp.stdout}\n${comp.stderr}`);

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
    const outFull = (await execFileAsync(exePath, [baseUrl, 'demo', demo.sign_pub, demo.demo_card, '-', 'full'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outFull, /FULL_E2E_OK/);

    // 2. 错误公钥拦截（返回 ERR_SIGNATURE）
    const bogusPub = generateAppSignKeyPair().sign_pub;
    const outBad = (await execFileAsync(exePath, [baseUrl, 'demo', bogusPub, demo.demo_card, '-', 'bad_sig'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outBad, /BAD_SIG_OK/);

    // 3. IPv6 [::1] 连接与验签
    if (baseUrlV6) {
      const outV6 = (await execFileAsync(exePath, [baseUrlV6, 'demo', demo.sign_pub, demo.demo_card, '-', 'ping'], {
        encoding: 'utf8',
      })).stdout;
      assert.match(outV6, /PING_OK/);
    }

    // 4. 按应用独立密钥无停机轮换（配置主公钥+备用公钥 -> 服务端升格 -> C++ 无需改代码依然验签通过）
    const st = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/sign-key/standby',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'AdminPassword123' },
    });
    const nextPub = st.json().data.sign_pub_next;
    assert.ok(nextPub);

    const pr = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/sign-key/promote',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'AdminPassword123' },
    });
    assert.equal(pr.statusCode, 200);

    // 旧公钥 + 备用新公钥组合：升格后立刻自动走备用公钥验签通过
    const outRotate = (await execFileAsync(exePath, [baseUrl, 'demo', demo.sign_pub, demo.demo_card, nextPub, 'ping'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outRotate, /PING_OK/);

    // 仅旧公钥（无备用公钥）：升格后必须拒绝
    const outOldReject = (await execFileAsync(exePath, [baseUrl, 'demo', demo.sign_pub, demo.demo_card, '-', 'bad_sig'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outOldReject, /BAD_SIG_OK/);

    // 5. 程序指纹自动上报与服务端强制拦截（无需客户端传额外开关，mixrauth_init 默认自动上报自身 EXE 的 SHA-256）
    const enRes = await app.inject({
      method: 'PUT',
      url: '/admin/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { integrity_mode: 'enforce' },
    });
    assert.equal(enRes.statusCode, 200);

    // 登记一条不匹配的假指纹 -> 强制拦截必须返回 MIXRAUTH_INTEGRITY_FAILED (1027)
    const fakeHashRes = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: '0'.repeat(64), version: '1.0.0', note: 'mismatch' },
    });
    assert.equal(fakeHashRes.statusCode, 200);
    const outIntReject = (await execFileAsync(exePath, [baseUrl, 'demo', nextPub, demo.demo_card, '-', 'integrity_reject'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outIntReject, /INTEGRITY_REJECT_OK/);

    // 登记 sdk_e2e.exe 真实 SHA-256 -> 无需改动任何客户端代码直接验签登录通过
    const realSha256 = crypto.createHash('sha256').update(fs.readFileSync(exePath)).digest('hex');
    const realHashRes = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: realSha256, version: '1.0.0', note: 'sdk_e2e' },
    });
    assert.equal(realHashRes.statusCode, 200);
    const outIntOk = (await execFileAsync(exePath, [baseUrl, 'demo', nextPub, demo.demo_card, '-', 'integrity_ok'], {
      encoding: 'utf8',
    })).stdout;
    assert.match(outIntOk, /INTEGRITY_PASS_OK/);
  });
});
