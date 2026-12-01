import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { after, describe, it } from 'node:test';

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mixrauth-e2e-'));
process.env.DATA_DIR = tmpDir;
process.env.LOG_LEVEL = 'silent';

const { db } = await import('../../src/db/index.js');
const { migrate } = await import('../../src/db/schema.js');
const { buildApp } = await import('../../src/app.js');
const { md5Hex, verifyResponse } = await import('../../src/crypto/index.js');
const { closeFunctionPool } = await import('../../src/worker/function-pool.js');
const { E } = await import('../../src/errors.js');

migrate();

let app = await buildApp({ logger: false });

after(async () => {
  await app.close();
  await closeFunctionPool();
  try {
    db.close();
  } catch {
    /* already closed */
  }
  fs.rmSync(tmpDir, { recursive: true, force: true });
});

async function v2Call(
  endpoint: string,
  appId: string,
  signPub: string,
  body: Record<string, unknown>,
  token?: string,
) {
  const nonce = crypto.randomBytes(12).toString('base64url');
  const headers: Record<string, string> = {
    'content-type': 'application/json',
    'x-app-id': appId,
    'x-nonce': nonce,
  };
  if (token) headers.authorization = `Bearer ${token}`;
  const res = await app.inject({ method: 'POST', url: endpoint, headers, payload: body });
  assert.equal(res.statusCode, 200, `${endpoint} status ${res.statusCode}: ${res.body}`);
  const sig = String(res.headers['x-sig'] || '');
  assert.ok(sig, `${endpoint} missing X-Sig header`);
  assert.equal(
    verifyResponse(signPub, appId, endpoint, nonce, res.body, sig),
    true,
    `${endpoint} X-Sig ECDSA P-256 verification failed`,
  );
  const parsed = JSON.parse(res.body) as { code: number; msg: string; ts: number; nonce: string; data: any };
  assert.equal(parsed.nonce, nonce, `${endpoint} nonce mismatch`);
  return parsed;
}

describe('MixrAuth 全链路集成测试', () => {
  let adminToken = '';
  let demoPub = '';
  let demoCard = '';
  let clientToken = '';

  it('1. 首次安装初始化 + 预置演示应用 demo + 防重复安装', async () => {
    const st0 = await app.inject({ method: 'GET', url: '/install/api/status' });
    assert.equal(st0.json().data.installed, false);

    const fin = await app.inject({
      method: 'POST',
      url: '/install/api/finish',
      payload: {
        username: 'super',
        password: 'SuperPassword123',
        site_url: 'auth.mixrnet.com',
        seed_demo: true,
      },
    });
    assert.equal(fin.statusCode, 200, fin.body);
    const data = fin.json().data;
    assert.ok(data.token);
    assert.equal(data.demo.app_id, 'demo');
    assert.ok(data.demo.sign_pub);
    assert.match(data.demo.demo_card, /^DEMO-/);

    adminToken = data.token;
    demoPub = data.demo.sign_pub;
    demoCard = data.demo.demo_card;

    const st1 = await app.inject({ method: 'GET', url: '/install/api/status' });
    assert.equal(st1.json().data.installed, true);

    // 重复调用安装接口必须被拒绝
    const again = await app.inject({
      method: 'POST',
      url: '/install/api/finish',
      payload: { username: 'hacker', password: 'Password123' },
    });
    assert.equal(again.statusCode, 400);
  });

  it('2. 系统设置直写 SQLite 实时生效 + 单库快照热备', async () => {
    const s0 = await app.inject({ method: 'GET', url: '/admin/api/settings', headers: { authorization: `Bearer ${adminToken}` } });
    assert.equal(s0.json().data.brand_name, 'MixrAuth');
    assert.equal(s0.json().data.site_url, 'https://auth.mixrnet.com');

    const s1 = await app.inject({
      method: 'PUT',
      url: '/admin/api/settings',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { brand_name: 'NovaAuth', login_captcha: 'off', log_retention_days: 45 },
    });
    assert.equal(s1.statusCode, 200);
    assert.equal(s1.json().data.brand_name, 'NovaAuth');
    assert.equal(s1.json().data.login_captcha, 'off');
    assert.equal(s1.json().data.log_retention_days, 45);

    const pubStatus = await app.inject({ method: 'GET', url: '/install/api/status' });
    assert.equal(pubStatus.json().data.brand_name, 'NovaAuth');

    const cap = await app.inject({ method: 'GET', url: '/admin/api/captcha' });
    assert.equal(cap.json().data.mode, 'off');

    const bk = await app.inject({
      method: 'POST',
      url: '/admin/api/backup/download',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(bk.statusCode, 200);
    assert.equal(bk.rawPayload.subarray(0, 16).toString('utf8'), 'SQLite format 3\0');
  });

  it('3. 客户端签名协议全流程：初始化、查询、登录、心跳热更新、云函数、扣点、云数据、资源流式下载', async () => {
    const hwid = 'HWID-TEST-MACHINE-001';

    // 无状态应用初始化：按 X-App-Id 一次拉取品牌名、心跳间隔、解绑扣时、试用开关、版本更新与公告
    const init = await v2Call('/api/v1/init', 'demo', demoPub, { version: '1.0.0', hwid });
    assert.equal(init.code, E.OK);
    assert.equal(init.msg, '初始化成功');
    assert.equal(init.data.brand_name, 'NovaAuth');
    assert.equal(init.data.app_id, 'demo');
    assert.equal(init.data.status, 'enabled');
    assert.equal(init.data.frozen, false);
    assert.equal(init.data.heartbeat_interval, 30);
    assert.equal(init.data.max_unbinds, 10);
    assert.equal(init.data.unbind_deduct_hours, 2);
    assert.equal(init.data.trial_enabled, true);
    assert.equal(init.data.update.latest_version, '1.0.0');
    assert.ok(Array.isArray(init.data.announcements) && init.data.announcements.length >= 1);

    // 查询：预估解绑扣时与免费解绑次数
    const q0 = await v2Call('/api/v1/query', 'demo', demoPub, { card_key: demoCard, hwid });
    assert.equal(q0.code, E.OK);
    assert.equal(q0.data.status, 'unused');
    assert.equal(q0.data.free_unbinds_left, 2);
    assert.equal(q0.data.unbind_deduct_hours, 2);

    // 登录激活
    const login = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: demoCard, hwid, version: '1.0.0' });
    assert.equal(login.code, E.OK);
    assert.ok(login.data.token);
    assert.equal(login.data.points, 100);
    assert.equal(login.data.vars.hello, '欢迎使用 MixrAuth！');
    clientToken = login.data.token;

    // 管理员修改变量，心跳检测 vars_version 变化自动热推新变量
    const oldVarsVer = login.data.vars_version;
    const updVar = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/variables',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { key: 'hello', value: '热更新后的欢迎语', trial_visible: true },
    });
    assert.equal(updVar.statusCode, 200);

    const updApp = await app.inject({
      method: 'PUT',
      url: '/admin/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { heartbeat_interval: 15 },
    });
    assert.equal(updApp.statusCode, 200);

    const hb = await v2Call('/api/v1/heartbeat', 'demo', demoPub, { vars_version: oldVarsVer }, clientToken);
    assert.equal(hb.code, E.OK);
    assert.equal(hb.data.heartbeat_interval, 15);
    assert.equal(hb.data.vars_version, oldVarsVer + 1);
    assert.equal(hb.data.vars.hello, '热更新后的欢迎语');

    // 免费云函数 add_fn
    const fnAdd = await v2Call('/api/v1/call', 'demo', demoPub, { name: 'add_fn', params: { a: 19, b: 23 } }, clientToken);
    assert.equal(fnAdd.code, E.OK);
    assert.equal(fnAdd.data.result.sum, 42);

    // 收费云函数 quote（扣 1 点）
    const fnQuote = await v2Call('/api/v1/call', 'demo', demoPub, { name: 'quote', params: { symbol: 'BTC' } }, clientToken);
    assert.equal(fnQuote.code, E.OK);
    assert.equal(fnQuote.data.points, 99);
    assert.equal(fnQuote.data.result.symbol, 'BTC');

    // 扣点接口
    const pts = await v2Call('/api/v1/consume-points', 'demo', demoPub, { amount: 4, reason: 'test' }, clientToken);
    assert.equal(pts.code, E.OK);
    assert.equal(pts.data.points, 95);

    // 卡密云端 KV 读写与删除
    const setKv = await v2Call('/api/v1/card-data', 'demo', demoPub, { op: 'set', key: 'theme', value: 'dark' }, clientToken);
    assert.equal(setKv.code, E.OK);
    const getKv = await v2Call('/api/v1/card-data', 'demo', demoPub, { op: 'get', key: 'theme' }, clientToken);
    assert.equal(getKv.data.value, 'dark');
    const delKv = await v2Call('/api/v1/card-data', 'demo', demoPub, { op: 'del', key: 'theme' }, clientToken);
    assert.equal(delKv.code, E.OK);

    // 资源列表 + 令牌 + 流式下载 + MD5 校验
    const resList = await v2Call('/api/v1/resources', 'demo', demoPub, {}, clientToken);
    assert.ok(resList.data.resources.some((r: any) => r.name === 'sample.bin'));
    const resTok = await v2Call('/api/v1/resource-token', 'demo', demoPub, { name: 'sample.bin' }, clientToken);
    assert.equal(resTok.code, E.OK);
    const dl = await app.inject({ method: 'GET', url: resTok.data.url });
    assert.equal(dl.statusCode, 200);
    assert.equal(md5Hex(dl.rawPayload), resTok.data.md5);
    assert.equal(dl.headers['x-content-md5'], resTok.data.md5);
  });

  it('4. SQLite 持久化会话：重建 Fastify 实例模拟服务端重启，既有会话不掉线', async () => {
    await app.close();
    app = await buildApp({ logger: false });
    const hb = await v2Call('/api/v1/heartbeat', 'demo', demoPub, {}, clientToken);
    assert.equal(hb.code, E.OK);
  });

  it('5. 自助解绑扣时逻辑：前 2 次免费扣 0h，第 3 次实扣 2h', async () => {
    const hwid = 'HWID-TEST-MACHINE-001';
    // 1st unbind (free, deduct 0)
    const u1 = await v2Call('/api/v1/unbind', 'demo', demoPub, { card_key: demoCard, hwid });
    assert.equal(u1.code, E.OK);
    assert.match(u1.msg, /免费次数/);
    assert.equal(u1.data.free_unbind, true);
    assert.equal(u1.data.deduct_hours, 0);
    assert.equal(u1.data.free_unbinds_left, 1);

    // Re-login & 2nd unbind (free, deduct 0)
    await v2Call('/api/v1/login', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-2', version: '1.0.0' });
    const u2 = await v2Call('/api/v1/unbind', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-2' });
    assert.equal(u2.code, E.OK);
    assert.equal(u2.data.free_unbind, true);
    assert.equal(u2.data.deduct_hours, 0);
    assert.equal(u2.data.free_unbinds_left, 0);

    // Re-login & 3rd unbind (paid, deduct 2h!)
    const l3 = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-3', version: '1.0.0' });
    assert.equal(l3.msg, '登录成功');
    const beforeExp = l3.data.expire_at;
    const u3 = await v2Call('/api/v1/unbind', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-3' });
    assert.equal(u3.code, E.OK);
    assert.match(u3.msg, /扣除 2 小时/);
    assert.equal(u3.data.free_unbind, false);
    assert.equal(u3.data.deduct_hours, 2);
    assert.equal(u3.data.expire_at, beforeExp - 2 * 3600_000);
  });

  it('6. 按应用独立 P-256 密钥无停机轮换（standby -> promote）', async () => {
    const rStandby = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/sign-key/standby',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'SuperPassword123' },
    });
    assert.equal(rStandby.statusCode, 200);
    const nextPub = rStandby.json().data.sign_pub_next;
    assert.ok(nextPub && nextPub !== demoPub);

    // 备用阶段仍用旧密钥签名
    await v2Call('/api/v1/announcements', 'demo', demoPub, {});

    // 升格新密钥
    const rPromote = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/sign-key/promote',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'SuperPassword123' },
    });
    assert.equal(rPromote.statusCode, 200);
    assert.equal(rPromote.json().data.sign_pub, nextPub);
    assert.equal(rPromote.json().data.sign_pub_next, null);

    // 现在必须用新公钥验签通过
    await v2Call('/api/v1/announcements', 'demo', nextPub, {});
    demoPub = nextPub;
  });

  it('7. 多级代理防价格倒挂、余额划转与自助制卡', async () => {
    const ctsRes = await app.inject({
      method: 'GET',
      url: '/admin/api/apps/demo/card-types',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const monthCt = ctsRes.json().data.find((c: any) => c.name === '月卡');
    assert.ok(monthCt);

    // 管理员创建一级代理（月卡拿货价 3000 分 = 30 元，余额 10000 分）
    const ag1Res = await app.inject({
      method: 'POST',
      url: '/admin/api/agents',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: {
        username: 'agent1',
        password: 'AgentPassword1',
        balance: 10000,
        max_sub_agents: 5,
        caps: ['sub_agent', 'ban', 'unbind'],
        perms: [{ card_type_id: monthCt.id, price: 3000 }],
      },
    });
    assert.equal(ag1Res.statusCode, 200, ag1Res.body);

    const ag1Login = await app.inject({
      method: 'POST',
      url: '/agent/api/login',
      payload: { username: 'agent1', password: 'AgentPassword1' },
    });
    assert.equal(ag1Login.statusCode, 200);
    const ag1Token = ag1Login.json().data.token;

    // 试图以 2000 分（低于自己 3000 分拿货价）建下级 -> 防价格倒挂拒绝
    const badSub = await app.inject({
      method: 'POST',
      url: '/agent/api/sub-agents',
      headers: { authorization: `Bearer ${ag1Token}` },
      payload: {
        username: 'agent2_bad',
        password: 'AgentPassword2',
        perms: [{ card_type_id: monthCt.id, price: 2000 }],
      },
    });
    assert.equal(badSub.statusCode, 400);

    // 以 3500 分建下级并划转 4000 分初始余额
    const goodSub = await app.inject({
      method: 'POST',
      url: '/agent/api/sub-agents',
      headers: { authorization: `Bearer ${ag1Token}` },
      payload: {
        username: 'agent2',
        password: 'AgentPassword2',
        balance: 4000,
        caps: ['unbind'],
        perms: [{ card_type_id: monthCt.id, price: 3500 }],
      },
    });
    assert.equal(goodSub.statusCode, 200, goodSub.body);

    // 二级代理登录并制 1 张月卡（扣 3500 分，余 500 分）
    const ag2Login = await app.inject({
      method: 'POST',
      url: '/agent/api/login',
      payload: { username: 'agent2', password: 'AgentPassword2' },
    });
    const ag2Token = ag2Login.json().data.token;
    const makeRes = await app.inject({
      method: 'POST',
      url: '/agent/api/cards/make',
      headers: { authorization: `Bearer ${ag2Token}` },
      payload: { card_type_id: monthCt.id, count: 1 },
    });
    assert.equal(makeRes.statusCode, 200, makeRes.body);
    assert.equal(makeRes.json().data.total_cost, 3500);
    assert.equal(makeRes.json().data.balance, 500);
    assert.equal(makeRes.json().data.cards.length, 1);
  });

  it('8. 云函数沙箱安全：失败自动退点 & 拒绝 async Promise', async () => {
    // 创建一个会抛错且扣 5 点的云函数
    const saveFn = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/functions',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: {
        name: 'boom_fn',
        code: 'function main() { throw new Error("intentional boom"); }',
        cost: 5,
      },
    });
    assert.equal(saveFn.statusCode, 200);

    // 先用新会话登录
    const l = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-4', version: '1.0.0' });
    const ptsBefore = l.data.points;
    const boom = await v2Call('/api/v1/call', 'demo', demoPub, { name: 'boom_fn', params: {} }, l.data.token);
    assert.equal(boom.code, E.FUNC_ERROR);

    // 确认点数原封不动退回
    const qAfter = await v2Call('/api/v1/query', 'demo', demoPub, { card_key: demoCard });
    assert.equal(qAfter.data.points, ptsBefore);

    // 在线测试拦截 async 函数
    const asyncTest = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/functions/test',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { code: 'async function main() { return 1; }' },
    });
    assert.equal(asyncTest.statusCode, 400);

    // 在线测试支持 console.log 调试输出与自定义模拟 ctx
    const dbgTest = await app.inject({
      method: 'POST',
      url: '/admin/api/apps/demo/functions/test',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: {
        code: `function main(params, ctx) {
          console.log('ver=', ctx.version, 'trial=', ctx.isTrial);
          console.warn('check', params.x);
          return { sig: ctx.sha256(String(params.x)), ver: ctx.version, trial: ctx.isTrial };
        }`,
        params: { x: 42 },
        mock_ctx: { isTrial: true, version: '2.5.0' },
      },
    });
    assert.equal(dbgTest.statusCode, 200);
    const dbgBody = dbgTest.json() as {
      code: number;
      data: { result: { sig: string; ver: string; trial: boolean }; logs: string[]; ctx: { isTrial: boolean; version: string } };
    };
    assert.equal(dbgBody.code, 0);
    assert.equal(dbgBody.data.result.ver, '2.5.0');
    assert.equal(dbgBody.data.result.trial, true);
    assert.equal(dbgBody.data.result.sig.length, 64);
    assert.equal(dbgBody.data.logs.length, 2);
    assert.match(dbgBody.data.logs[0]!, /ver= 2\.5\.0/);
    assert.match(dbgBody.data.logs[1]!, /^\[warn\] check 42$/);
    assert.equal(dbgBody.data.ctx.isTrial, true);
  });
});
