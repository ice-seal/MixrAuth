/**
 * MixrGuard 独立防破解模块自动化集成测试：
 * - 验证独立编译（零 mixrauth 依赖、零 bcrypt/winhttp 依赖，MSVC /std:c++17 /O2 /W4 /WX）；
 * - 扫描编译产物二进制，确保编译期加密字符串与动态解析 API 名称不出现明文或 IAT 导入；
 * - 运行测试程序验证所有防破解子模块在真实 Windows 环境下的正确性与篡改检出能力。
 */
import assert from 'node:assert/strict';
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
const fixtureCpp = path.resolve(__dirname, '..', 'fixtures', 'guard_test.cpp');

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

describe('MixrGuard 独立防破解模块测试', { skip: !vcvars }, () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mixrguard-cpp-'));
  const exePath = path.join(tmpDir, 'guard_test.exe');

  after(() => {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  });

  it('阶段 1：/O2 /W4 /WX 独立编译，验证零明文字符串、零敏感 IAT 导入与加密内存防篡改', async () => {
    const buildBat = path.join(tmpDir, 'build_guard.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\ncl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX /I"${sdkDir}" "${fixtureCpp}" /Fe:"${exePath}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `MSVC 编译失败:\n${comp.stdout}\n${comp.stderr}`);

    // 1. 扫描 /O2 编译出的 .exe 原始字节：所有加密字符串与动态 API 名不得留明文或进入 IAT
    const exeBytes = fs.readFileSync(exePath);
    const forbiddenAscii = [
      'SECRET_MIXR_URL_998172',
      'SUPER_SECRET_PUBKEY_XYZ',
      'DEMO-SECRET-TOKEN-4421',
      'NtQueryInformationProcess',
      'mixrauth_init',
    ];
    for (const s of forbiddenAscii) {
      assert.equal(exeBytes.includes(Buffer.from(s, 'ascii')), false, `二进制中不应出现明文 ASCII: ${s}`);
    }
    const forbiddenWide = ['SECRET_WIDE_PATH_7741', 'ntdll.dll'];
    for (const w of forbiddenWide) {
      assert.equal(exeBytes.includes(Buffer.from(w, 'utf16le')), false, `二进制中不应出现明文 UTF-16LE: ${w}`);
    }

    // 2. 运行真实测试程序，验证全部阶段 1 断言通过
    const out = (await execFileAsync(exePath, [], { encoding: 'utf8' })).stdout;
    assert.match(out, /GUARD_PHASE1_OK/);
  });
});
