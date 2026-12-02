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

  it('全 5 阶段：/O2 /W4 /WX 独立编译与构建后封签，验证零明文、零敏感 IAT、静态 1 字节补丁捕获、防环回劫持、结构混淆与互锁延迟处置', async () => {
    const sealerPath = path.join(tmpDir, 'mixr_seal.exe');
    const sealerCpp = path.join(sdkDir, 'tools', 'mixr_seal.cpp');
    const buildBat = path.join(tmpDir, 'build_guard.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\n` +
        `cl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX "${sealerCpp}" /Fe:"${sealerPath}" || exit /b 1\r\n` +
        `cl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX /guard:cf /I"${sdkDir}" "${fixtureCpp}" /Fe:"${exePath}" /link /GUARD:CF || exit /b 1\r\n` +
        `"${sealerPath}" "${exePath}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `MSVC 编译或封签失败:\n${comp.stdout}\n${comp.stderr}`);

    // 1. 扫描 /O2 编译并封签后的 .exe 原始字节：所有加密字符串、占位魔数、特征名与动态 API 名不得留明文或进入 IAT
    const exeBytes = fs.readFileSync(exePath);
    const forbiddenAscii = [
      'MXSEAL01',
      'WHITEBOX_SEAL_SECRET_8842',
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
      'GetIpAddrTable',
      'getaddrinfo',
      'code_tamper',
      'net_hijack',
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
      'iphlpapi.dll',
      'ws2_32.dll',
      'ce_mcp',
      'ida_mcp',
      'frida-agent',
      'scyllahide',
      'cheatengine',
    ];
    for (const w of forbiddenWide) {
      assert.equal(exeBytes.includes(Buffer.from(w, 'utf16le')), false, `二进制中不应出现明文 UTF-16LE: ${w}`);
    }

    // 2. 运行常规主模式（验证 TLS 抢跑 + 静态封签 + 环回劫持 + 结构混淆 + 蜜罐 + 全部防破解维度零误报通过）
    const out = (await execFileAsync(exePath, [], { encoding: 'utf8' })).stdout;
    assert.match(out, /GUARD_ALL_PHASES_OK/);

    // 3. 运行强力动态代码禁令子模式（验证内核直接拒绝 VirtualAlloc(RWX)）
    const outStrict = (await execFileAsync(exePath, ['--strict-dyn'], { encoding: 'utf8' })).stdout;
    assert.match(outStrict, /GUARD_STRICT_DYN_OK/);

    // 4. 模拟攻击者静态改写磁盘 EXE 的 .text 仅 1 字节（0xCC 填充字节 -> 0x90 NOP），验证构建后封签与静默毒化精准捕获
    const patchedPath = path.join(tmpDir, 'guard_test_patched.exe');
    const patchedBuf = Buffer.from(exeBytes);
    const peOff = patchedBuf.readInt32LE(0x3c);
    const numSecs = patchedBuf.readUInt16LE(peOff + 6);
    const optSize = patchedBuf.readUInt16LE(peOff + 20);
    const secStart = peOff + 24 + optSize;
    let textRaw = 0;
    let textLen = 0;
    for (let i = 0; i < numSecs; i++) {
      const off = secStart + i * 40;
      const chars = patchedBuf.readUInt32LE(off + 36);
      if ((chars & 0x20000000) !== 0 && (chars & 0x80000000) === 0) {
        textLen = Math.min(patchedBuf.readUInt32LE(off + 8) || patchedBuf.readUInt32LE(off + 16), patchedBuf.readUInt32LE(off + 16));
        textRaw = patchedBuf.readUInt32LE(off + 20);
        break;
      }
    }
    assert.ok(textRaw > 0 && textLen > 0x1000, '未能解析 .text 节范围');
    const slice0End = textRaw + Math.floor(textLen / 8);
    let flipped = false;
    for (let p = textRaw + 0x100; p + 4 < slice0End; p++) {
      if (patchedBuf[p] === 0xcc && patchedBuf[p + 1] === 0xcc && patchedBuf[p + 2] === 0xcc && patchedBuf[p + 3] === 0xcc) {
        patchedBuf[p + 1] = 0x90;
        flipped = true;
        break;
      }
    }
    assert.ok(flipped, '未在 .text 分片 0 中找到用于模拟 1 字节静态补丁的对齐填充字节');
    fs.writeFileSync(patchedPath, patchedBuf);
    const outPatched = (await execFileAsync(patchedPath, ['--expect-seal-tamper'], { encoding: 'utf8' })).stdout;
    assert.match(outPatched, /GUARD_STATIC_PATCH_CAUGHT_OK/);
  });

  it('零 SDK 独立开箱示例（standalone_app.cpp）：10 行一键宏独立编译封签、正常跑通并精准阻断 1 字节静态补丁', async () => {
    const sealerPath = path.join(tmpDir, 'mixr_seal_ex.exe');
    const sealerCpp = path.join(sdkDir, 'tools', 'mixr_seal.cpp');
    const exampleCpp = path.join(sdkDir, 'guard', 'example', 'standalone_app.cpp');
    const exampleExe = path.join(tmpDir, 'standalone_app.exe');
    const buildBat = path.join(tmpDir, 'build_standalone.cmd');
    fs.writeFileSync(
      buildBat,
      `@echo off\r\ncall "${vcvars}" >nul || exit /b 1\r\ncd /d "${tmpDir}"\r\n` +
        `cl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX "${sealerCpp}" /Fe:"${sealerPath}" || exit /b 1\r\n` +
        `cl /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX /guard:cf "${exampleCpp}" /Fe:"${exampleExe}" /link /GUARD:CF || exit /b 1\r\n` +
        `"${sealerPath}" "${exampleExe}" || exit /b 1\r\n`,
      'utf8',
    );
    const comp = spawnSync('cmd.exe', ['/c', buildBat], { encoding: 'utf8', windowsHide: true });
    assert.equal(comp.status, 0, `standalone_app 编译或封签失败:\n${comp.stdout}\n${comp.stderr}`);

    // 确认白盒加密串与封签魔数不落明文
    const exBytes = fs.readFileSync(exampleExe);
    for (const s of ['MXSEAL01', 'ACME-PRO-2026', 'PREMIUM_ENGINE_V1', 'mixrauth']) {
      assert.equal(exBytes.includes(Buffer.from(s, 'ascii')), false, `standalone_app 不应出现明文: ${s}`);
    }

    // 1. 干净封签运行：验证 10 行一键接入全链路（EntryReceipt + SealedVar + RUN_PROTECTED + MIXR_SEAL_STR + WORKER）
    const outClean = (await execFileAsync(exampleExe, [], { encoding: 'utf8' })).stdout;
    assert.match(outClean, /STANDALONE_OK val=90/);

    // 2. 静态改 .text 分片 0 仅 1 字节：验证 MIXR_GUARD_RUN_PROTECTED 自动无分支切入降级桩且 MIXR_SEAL_STR 解成乱码
    const patchedEx = path.join(tmpDir, 'standalone_app_patched.exe');
    const pbuf = Buffer.from(exBytes);
    const peOff = pbuf.readInt32LE(0x3c);
    const numSecs = pbuf.readUInt16LE(peOff + 6);
    const optSize = pbuf.readUInt16LE(peOff + 20);
    const secStart = peOff + 24 + optSize;
    let textRaw = 0;
    let textLen = 0;
    for (let i = 0; i < numSecs; i++) {
      const off = secStart + i * 40;
      const chars = pbuf.readUInt32LE(off + 36);
      if ((chars & 0x20000000) !== 0 && (chars & 0x80000000) === 0) {
        textLen = Math.min(pbuf.readUInt32LE(off + 8) || pbuf.readUInt32LE(off + 16), pbuf.readUInt32LE(off + 16));
        textRaw = pbuf.readUInt32LE(off + 20);
        break;
      }
    }
    assert.ok(textRaw > 0 && textLen > 0x1000, '未能解析 standalone_app .text 节');
    const slice0End = textRaw + Math.floor(textLen / 8);
    let flipped = false;
    for (let p = textRaw + 0x100; p + 4 < slice0End; p++) {
      if (pbuf[p] === 0xcc && pbuf[p + 1] === 0xcc && pbuf[p + 2] === 0xcc && pbuf[p + 3] === 0xcc) {
        pbuf[p + 1] = 0x90;
        flipped = true;
        break;
      }
    }
    assert.ok(flipped, '未在 standalone_app .text 分片 0 找到填充字节');
    fs.writeFileSync(patchedEx, pbuf);
    const outTamper = (await execFileAsync(patchedEx, ['--expect-tamper'], { encoding: 'utf8' })).stdout;
    assert.match(outTamper, /STANDALONE_TAMPER_CAUGHT_OK/);
  });
});
