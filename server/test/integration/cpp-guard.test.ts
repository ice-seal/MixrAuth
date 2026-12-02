/**
 * MixrGuard 独立防破解模块自动化集成测试：
 * - 验证独立编译（零 mixrauth 依赖、零 bcrypt/winhttp 依赖，MSVC /std:c++17 /O2 /W4 /WX）；
 * - 扫描编译产物二进制，确保编译期加密字符串与动态解析 API 名称不出现明文或 IAT 导入；
 * - 运行测试程序验证各阶段防破解子模块在真实 Windows 环境下的正确性、零误报与攻击检出能力。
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

  it('全 4 阶段：/O2 /W4 /WX 独立编译，验证零明文、零敏感 IAT、反调试、防 Hook/注入、AI-MCP 管道与互锁延迟处置', async () => {
    const buildBat = path.join(tmpDir, 'build_guard.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\ncl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX /I"${sdkDir}" "${fixtureCpp}" /Fe:"${exePath}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `MSVC 编译失败:\n${comp.stdout}\n${comp.stderr}`);

    // 1. 扫描 /O2 编译出的 .exe 原始字节：所有加密字符串、特征名、原因标签与动态 API 名不得留明文或进入 IAT
    const exeBytes = fs.readFileSync(exePath);
    const forbiddenAscii = [
      'SECRET_MIXR_URL_998172',
      'SUPER_SECRET_PUBKEY_XYZ',
      'DEMO-SECRET-TOKEN-4421',
      'NtQueryInformationProcess',
      'NtSetInformationThread',
      'NtQueryInformationThread',
      'CheckRemoteDebuggerPresent',
      'SetProcessMitigationPolicy',
      'SetSecurityInfo',
      'ConvertStringSecurityDescriptorToSecurityDescriptorW',
      'K32QueryWorkingSetEx',
      'CreateToolhelp32Snapshot',
      'Thread32First',
      'Module32FirstW',
      'Process32FirstW',
      'OpenThread',
      'code_tamper',
      'mcp_pipe',
      'foreign_caller',
      'mixrauth_init',
    ];
    for (const s of forbiddenAscii) {
      assert.equal(exeBytes.includes(Buffer.from(s, 'ascii')), false, `二进制中不应出现明文 ASCII: ${s}`);
    }
    const forbiddenWide = [
      'SECRET_WIDE_PATH_7741',
      'ntdll.dll',
      'advapi32.dll',
      'ce_mcp',
      'ida_mcp',
      'frida-agent',
      'scyllahide',
      'cheatengine',
    ];
    for (const w of forbiddenWide) {
      assert.equal(exeBytes.includes(Buffer.from(w, 'utf16le')), false, `二进制中不应出现明文 UTF-16LE: ${w}`);
    }

    // 2. 运行常规主模式（验证 TLS 抢跑 + 全部 4 个阶段真实模拟攻击检测均通过且零误报）
    const out = (await execFileAsync(exePath, [], { encoding: 'utf8' })).stdout;
    assert.match(out, /GUARD_ALL_PHASES_OK/);

    // 3. 运行强力动态代码禁令子模式（验证内核直接拒绝 VirtualAlloc(RWX)）
    const outStrict = (await execFileAsync(exePath, ['--strict-dyn'], { encoding: 'utf8' })).stdout;
    assert.match(outStrict, /GUARD_STRICT_DYN_OK/);
  });
});
