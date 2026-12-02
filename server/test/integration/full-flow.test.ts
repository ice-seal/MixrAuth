import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { after, describe, it } from 'node:test';

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mixrauth-e2e-'));
process.env.DATA_DIR = tmpDir;
process.env.LOG_LEVEL = 'silent';

const { db, transaction } = await import('../../src/db/index.js');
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
    const s0 = await app.inject({ method: 'GET', url: '/console/api/settings', headers: { authorization: `Bearer ${adminToken}` } });
    assert.equal(s0.json().data.brand_name, 'MixrAuth');
    assert.equal(s0.json().data.site_url, 'https://auth.mixrnet.com');

    const s1 = await app.inject({
      method: 'PUT',
      url: '/console/api/settings',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { brand_name: 'NovaAuth', login_captcha: 'off', log_retention_days: 45 },
    });
    assert.equal(s1.statusCode, 200);
    assert.equal(s1.json().data.brand_name, 'NovaAuth');
    assert.equal(s1.json().data.login_captcha, 'off');
    assert.equal(s1.json().data.log_retention_days, 45);

    const pubStatus = await app.inject({ method: 'GET', url: '/install/api/status' });
    assert.equal(pubStatus.json().data.brand_name, 'NovaAuth');

    const cap = await app.inject({ method: 'GET', url: '/console/api/auth/captcha' });
    assert.equal(cap.json().data.mode, 'off');

    const bk = await app.inject({
      method: 'POST',
      url: '/console/api/backup/download',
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
      url: '/console/api/apps/demo/variables',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { key: 'hello', value: '热更新后的欢迎语', trial_visible: true },
    });
    assert.equal(updVar.statusCode, 200);

    const updApp = await app.inject({
      method: 'PUT',
      url: '/console/api/apps/demo',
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

  it('6. 按应用独立 P-256 签名密钥一键重置', async () => {
    const rReset = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/sign-key/reset',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { password: 'SuperPassword123' },
    });
    assert.equal(rReset.statusCode, 200);
    const nextPub = rReset.json().data.sign_pub;
    assert.ok(nextPub && nextPub !== demoPub);

    // 重置后必须用新公钥验签通过
    await v2Call('/api/v1/announcements', 'demo', nextPub, {});
    demoPub = nextPub;
  });

  it('7. 多级代理防价格倒挂、余额划转、统一接口查卡与越权拦截', async () => {
    const ctsRes = await app.inject({
      method: 'GET',
      url: '/console/api/apps/demo/card-types',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const monthCt = ctsRes.json().data.find((c: any) => c.name === '月卡');
    assert.ok(monthCt);

    // 管理员创建一级代理（月卡拿货价 3000 分 = 30 元，余额 10000 分）
    const ag1Res = await app.inject({
      method: 'POST',
      url: '/console/api/agents',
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
      url: '/console/api/auth/login',
      payload: { username: 'agent1', password: 'AgentPassword1' },
    });
    assert.equal(ag1Login.statusCode, 200, ag1Login.body);
    const ag1Token = ag1Login.json().data.token;
    assert.equal(ag1Login.json().data.user.kind, 'agent');
    assert.ok(ag1Login.json().data.user.permissions.includes('agents:manage'));

    // 试图以 2000 分（低于自己 3000 分拿货价）建下级 -> 防价格倒挂拒绝
    const badSub = await app.inject({
      method: 'POST',
      url: '/console/api/agents',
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
      url: '/console/api/agents',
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
      url: '/console/api/auth/login',
      payload: { username: 'agent2', password: 'AgentPassword2' },
    });
    assert.equal(ag2Login.statusCode, 200);
    const ag2Token = ag2Login.json().data.token;
    const makeRes = await app.inject({
      method: 'POST',
      url: '/console/api/cards/make',
      headers: { authorization: `Bearer ${ag2Token}` },
      payload: { card_type_id: monthCt.id, count: 1 },
    });
    assert.equal(makeRes.statusCode, 200, makeRes.body);
    assert.equal(makeRes.json().data.total_cost, 3500);
    assert.equal(makeRes.json().data.balance, 500);
    assert.equal(makeRes.json().data.cards.length, 1);

    // 管理员按代理筛选名下卡密 + 同条件实时销量统计（含时间范围、全代理筛选与 CSV 导出）
    const ag1Id = ag1Res.json().data.id;
    const ag2Id = goodSub.json().data.id;
    const ag1Own = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(ag1Own.statusCode, 200);
    assert.equal(ag1Own.json().data.total, 0);
    assert.equal(ag1Own.json().data.stats.total_amount, 0);

    const todayStart = new Date();
    todayStart.setHours(0, 0, 0, 0);
    const ag1Sub = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&with_stats=1&start_at=${todayStart.getTime()}&end_at=${Date.now() + 60_000}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(ag1Sub.statusCode, 200, ag1Sub.body);
    const ag1SubData = ag1Sub.json().data;
    assert.equal(ag1SubData.total, 1);
    assert.equal(ag1SubData.items[0].card_key, makeRes.json().data.cards[0]);
    assert.equal(ag1SubData.stats.total_cards, 1);
    assert.equal(ag1SubData.stats.total_amount, 3500);
    assert.equal(ag1SubData.stats.unused_cards, 1);
    assert.equal(ag1SubData.stats.by_card_type.length, 1);
    assert.equal(ag1SubData.stats.by_card_type[0].card_type, '月卡');

    // 全部代理卡密汇总 + 时间区间筛选排除未来数据
    const allAgentsCards = await app.inject({
      method: 'GET',
      url: `/console/api/cards?agents_only=1&with_stats=1&card_type=${encodeURIComponent('月卡')}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(allAgentsCards.statusCode, 200);
    assert.equal(allAgentsCards.json().data.total, 1);
    assert.equal(allAgentsCards.json().data.stats.total_amount, 3500);
    assert.equal(allAgentsCards.json().data.stats.by_card_type.length, 1);

    const futureOnly = await app.inject({
      method: 'GET',
      url: `/console/api/cards?agents_only=1&with_stats=1&start_at=${Date.now() + 86400_000}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(futureOnly.statusCode, 200);
    assert.equal(futureOnly.json().data.total, 0);
    assert.equal(futureOnly.json().data.stats.total_amount, 0);

    const ag2Own = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag2Id}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(ag2Own.statusCode, 200);
    assert.equal(ag2Own.json().data.total, 1);

    const agentCardsCsv = await app.inject({
      method: 'GET',
      url: `/console/api/cards/export?format=csv&agents_only=1&start_at=${todayStart.getTime()}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(agentCardsCsv.statusCode, 200);
    assert.match(agentCardsCsv.body, /agent2/);
    assert.match(agentCardsCsv.body, /35\.00/);
    assert.match(agentCardsCsv.body, new RegExp(makeRes.json().data.cards[0]));

    // 按激活口径 vs 按制卡口径：10 天前制卡、今日激活的卡密，在今日「按制卡」为 0、今日「按激活」为 1
    const agentCardKey = makeRes.json().data.cards[0] as string;
    const tenDaysAgo = Date.now() - 10 * 86400_000;
    db.prepare('UPDATE cards SET created_at = ? WHERE card_key = ?').run(tenDaysAgo, agentCardKey);

    const actBefore = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&time_field=activated&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(actBefore.statusCode, 200);
    assert.equal(actBefore.json().data.total, 0);

    const unactBefore = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&status=unactivated&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(unactBefore.statusCode, 200);
    assert.equal(unactBefore.json().data.total, 1);

    const actLogin = await v2Call('/api/v1/login', 'demo', demoPub, {
      card_key: agentCardKey,
      hwid: 'HWID-AGENT-SALE-1',
      version: '1.0.0',
    });
    assert.equal(actLogin.code, E.OK);

    const unactAfter = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&status=unactivated&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(unactAfter.statusCode, 200);
    assert.equal(unactAfter.json().data.total, 0);

    const todayCreated = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&time_field=created&start_at=${todayStart.getTime()}&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(todayCreated.statusCode, 200);
    assert.equal(todayCreated.json().data.total, 0);

    const todayActivated = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}&include_sub=1&time_field=activated&start_at=${todayStart.getTime()}&with_stats=1`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(todayActivated.statusCode, 200);
    assert.equal(todayActivated.json().data.total, 1);
    assert.equal(todayActivated.json().data.stats.total_cards, 1);
    assert.equal(todayActivated.json().data.stats.valid_cards, 1);
    assert.equal(todayActivated.json().data.stats.total_amount, 3500);

    // 代理复用统一 /console/api/cards 同样支持激活时间、卡种、指定下级过滤与越权拦截
    const ag1PortalAct = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag2Id}&time_field=activated&start_at=${todayStart.getTime()}&with_stats=1&card_type=${encodeURIComponent('月卡')}`,
      headers: { authorization: `Bearer ${ag1Token}` },
    });
    assert.equal(ag1PortalAct.statusCode, 200, ag1PortalAct.body);
    assert.equal(ag1PortalAct.json().data.total, 1);
    assert.equal(ag1PortalAct.json().data.stats.total_amount, 3500);

    // 越权校验：二级代理不可查询上级代理的卡密
    const ag2Forbidden = await app.inject({
      method: 'GET',
      url: `/console/api/cards?owner_agent_id=${ag1Id}`,
      headers: { authorization: `Bearer ${ag2Token}` },
    });
    assert.equal(ag2Forbidden.statusCode, 403);

    // 管理员直属卡密（owner_agent_id IS NULL）筛选排除代理卡密
    const adminDirect = await app.inject({
      method: 'GET',
      url: '/console/api/cards?admin_only=1&with_stats=1',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(adminDirect.statusCode, 200);
    assert.ok(adminDirect.json().data.total >= 1);
    assert.ok(adminDirect.json().data.items.every((c: any) => c.owner_agent_id === null));
  });

  it('8. 云函数沙箱安全：失败自动退点 & 拒绝 async Promise', async () => {
    // 创建一个会抛错且扣 5 点的云函数
    const saveFn = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/functions',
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
      url: '/console/api/apps/demo/functions/test',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { code: 'async function main() { return 1; }' },
    });
    assert.equal(asyncTest.statusCode, 400);

    // 在线测试支持 console.log 调试输出与自定义模拟 ctx
    const dbgTest = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/functions/test',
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

  it('9. 卡种单机周期限用规则：同卡重登/重绑不重复计数、超限拒绝并入风控、滚动周期重置与终身限用', async () => {
    // 创建「7天限用1次」的体验日卡
    const ctRes = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/card-types',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: {
        name: '特惠日卡',
        duration_seconds: 86400,
        price: 100,
        max_devices: 1,
        prefix: 'PROMO',
        free_unbinds: 2,
        free_unbind_period_days: 7,
        hwid_use_limit: 1,
        hwid_use_period_days: 7,
      },
    });
    assert.equal(ctRes.statusCode, 200, ctRes.body);
    const ct = ctRes.json().data;
    assert.equal(ct.hwid_use_limit, 1);
    assert.equal(ct.hwid_use_period_days, 7);

    // 批量生成 3 张该卡种卡密
    const genRes = await app.inject({
      method: 'POST',
      url: '/console/api/cards/generate',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', card_type_id: ct.id, count: 3 },
    });
    assert.equal(genRes.statusCode, 200, genRes.body);
    const [k1, k2, k3] = genRes.json().data.cards as [string, string, string];

    const hwidA = 'HWID-CT-LIMIT-A';
    const hwidB = 'HWID-CT-LIMIT-B';

    // 1. 设备 A 激活 k1 -> 成功
    const l1 = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k1, hwid: hwidA, version: '1.0.0' });
    assert.equal(l1.code, E.OK);

    // 2. 设备 A 重复登录同一张卡 k1 -> 不消耗新配额，依然成功
    const l1Again = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k1, hwid: hwidA, version: '1.0.0' });
    assert.equal(l1Again.code, E.OK);

    // 3. 设备 A 自助解绑 k1 后同机重绑 k1 -> 同一卡密不重复计数，依然成功
    const u1 = await v2Call('/api/v1/unbind', 'demo', demoPub, { card_key: k1, hwid: hwidA });
    assert.equal(u1.code, E.OK);
    const l1Rebind = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k1, hwid: hwidA, version: '1.0.0' });
    assert.equal(l1Rebind.code, E.OK);

    // 4. 设备 A 尝试再激活同卡种的第 2 张卡 k2 -> 被 1030 拦截，且 k2 保持 unused 未被误激活
    const l2Denied = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k2, hwid: hwidA, version: '1.0.0' });
    assert.equal(l2Denied.code, E.CARD_TYPE_LIMIT);
    assert.match(l2Denied.msg, /每 7 天最多使用 1 次/);
    const q2 = await v2Call('/api/v1/query', 'demo', demoPub, { card_key: k2 });
    assert.equal(q2.data.status, 'unused');

    // 风控拦截事件列表应记录 card_type_limit
    const riskRes = await app.inject({
      method: 'GET',
      url: '/console/api/risk-events?app_id=demo&pageSize=10',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(riskRes.statusCode, 200);
    assert.ok(riskRes.json().data.items.some((it: any) => it.action === 'card_type_limit' && it.card_key === k2));

    // 5. 设备 B 激活 k2 -> 独立计数，成功
    const l2Other = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k2, hwid: hwidB, version: '1.0.0' });
    assert.equal(l2Other.code, E.OK);

    // 6. 将设备 A 的历史使用时间回拨 8 天（超出 7 天滚动周期）-> 设备 A 可再次使用 k3
    db.prepare('UPDATE card_type_hwid_uses SET used_at = ? WHERE card_type_id = ? AND hwid = ?').run(
      Date.now() - 8 * 86400_000,
      ct.id,
      hwidA,
    );
    const l3 = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k3, hwid: hwidA, version: '1.0.0' });
    assert.equal(l3.code, E.OK);

    // 7. 将卡种改为「终身限用 1 次」（hwid_use_period_days = 0）并把所有历史记录回拨 1 年 -> 新卡仍被拦截
    const updCt = await app.inject({
      method: 'PUT',
      url: `/console/api/card-types/${ct.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { hwid_use_limit: 1, hwid_use_period_days: 0 },
    });
    assert.equal(updCt.statusCode, 200);
    assert.equal(updCt.json().data.hwid_use_period_days, 0);

    const gen4 = await app.inject({
      method: 'POST',
      url: '/console/api/cards/generate',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', card_type_id: ct.id, count: 1 },
    });
    const k4 = gen4.json().data.cards[0] as string;
    db.prepare('UPDATE card_type_hwid_uses SET used_at = ? WHERE card_type_id = ? AND hwid = ?').run(
      Date.now() - 365 * 86400_000,
      ct.id,
      hwidA,
    );
    const l4Denied = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k4, hwid: hwidA, version: '1.0.0' });
    assert.equal(l4Denied.code, E.CARD_TYPE_LIMIT);
    assert.match(l4Denied.msg, /累计最多使用 1 次/);

    // 8. 后台查询该卡种的机器限用记录并单独重置设备 A（不影响设备 B）
    const usesBefore = await app.inject({
      method: 'GET',
      url: `/console/api/card-types/${ct.id}/hwid-uses?q=${encodeURIComponent(hwidA)}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(usesBefore.statusCode, 200, usesBefore.body);
    assert.equal(usesBefore.json().data.total, 1);
    assert.equal(usesBefore.json().data.items[0].hwid, hwidA);
    assert.equal(usesBefore.json().data.items[0].reached_limit, true);

    const resetOne = await app.inject({
      method: 'POST',
      url: `/console/api/card-types/${ct.id}/hwid-uses/reset`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { hwid: hwidA },
    });
    assert.equal(resetOne.statusCode, 200, resetOne.body);
    assert.ok(resetOne.json().data.deleted >= 1);

    // 重置后设备 A 立即可以激活此前被拒的 k4，且设备 B 的记录仍在
    const l4Ok = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: k4, hwid: hwidA, version: '1.0.0' });
    assert.equal(l4Ok.code, E.OK);

    const usesAfterOne = await app.inject({
      method: 'GET',
      url: `/console/api/card-types/${ct.id}/hwid-uses`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(usesAfterOne.json().data.total, 2); // hwidA (k4) + hwidB (k2)

    // 9. 重置全部机器记录
    const resetAll = await app.inject({
      method: 'POST',
      url: `/console/api/card-types/${ct.id}/hwid-uses/reset`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: {},
    });
    assert.equal(resetAll.statusCode, 200, resetAll.body);
    assert.equal(resetAll.json().data.deleted, 2);

    const usesAfterAll = await app.inject({
      method: 'GET',
      url: `/console/api/card-types/${ct.id}/hwid-uses`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(usesAfterAll.json().data.total, 0);

    // 10. 重复调用 migrate() 保持幂等
    migrate();
  });

  it('10. 统一控制台 RBAC 权限矩阵、自适应看板与跨角色越权拦截', async () => {
    // 管理员创建只读运营账号 viewer1
    const mkViewer = await app.inject({
      method: 'POST',
      url: '/console/api/admins',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { username: 'viewer1', password: 'ViewerPassword1', role: 'viewer' },
    });
    assert.equal(mkViewer.statusCode, 200, mkViewer.body);

    // 跨表重名拦截：不能创建与现有代理同名的管理员，也不能创建与管理员同名的代理
    const dupAdmin = await app.inject({
      method: 'POST',
      url: '/console/api/admins',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { username: 'agent1', password: 'ViewerPassword1', role: 'viewer' },
    });
    assert.equal(dupAdmin.statusCode, 400);

    const dupAgent = await app.inject({
      method: 'POST',
      url: '/console/api/agents',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { username: 'super', password: 'AgentPassword1' },
    });
    assert.equal(dupAgent.statusCode, 400);

    // 只读管理员通过统一入口登录
    const vLogin = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'viewer1', password: 'ViewerPassword1' },
    });
    assert.equal(vLogin.statusCode, 200);
    const viewerToken = vLogin.json().data.token;
    assert.equal(vLogin.json().data.user.role, 'viewer');

    // viewer 可读看板/设置/代理，但全部写接口返回 403
    const vDash = await app.inject({ method: 'GET', url: '/console/api/dashboard', headers: { authorization: `Bearer ${viewerToken}` } });
    assert.equal(vDash.statusCode, 200);
    assert.equal(vDash.json().data.kind, 'admin');

    const vWriteSet = await app.inject({
      method: 'PUT',
      url: '/console/api/settings',
      headers: { authorization: `Bearer ${viewerToken}` },
      payload: { brand_name: 'Hacked' },
    });
    assert.equal(vWriteSet.statusCode, 403);

    const vGen = await app.inject({
      method: 'POST',
      url: '/console/api/cards/generate',
      headers: { authorization: `Bearer ${viewerToken}` },
      payload: { app_id: 'demo', count: 1 },
    });
    assert.equal(vGen.statusCode, 403);

    // 代理登录并验证：自适应看板 kind=agent、代理树只读、全部平台管理接口返回 403
    const ag2Login = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'agent2', password: 'AgentPassword2' },
    });
    const ag2Token = ag2Login.json().data.token;

    const aDash = await app.inject({ method: 'GET', url: '/console/api/dashboard', headers: { authorization: `Bearer ${ag2Token}` } });
    assert.equal(aDash.statusCode, 200);
    assert.equal(aDash.json().data.kind, 'agent');

    const aAgents = await app.inject({ method: 'GET', url: '/console/api/agents', headers: { authorization: `Bearer ${ag2Token}` } });
    assert.equal(aAgents.statusCode, 200);
    assert.equal(aAgents.json().data.kind, 'agent');
    assert.equal(aAgents.json().data.self.username, 'agent2');

    for (const url of ['/console/api/settings', '/console/api/apps', '/console/api/admins']) {
      const denied = await app.inject({ method: 'GET', url, headers: { authorization: `Bearer ${ag2Token}` } });
      assert.equal(denied.statusCode, 403, `agent must be denied ${url}`);
    }

    // 未开通 ban 权限的 agent2 执行封禁必须被 403 拒绝
    const ag2Ban = await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${ag2Token}` },
      payload: { ids: [1], action: 'ban' },
    });
    assert.equal(ag2Ban.statusCode, 403);

    // 未开通 sub_agent 权限的 agent2 不能创建下级代理
    const ag2MkSub = await app.inject({
      method: 'POST',
      url: '/console/api/agents',
      headers: { authorization: `Bearer ${ag2Token}` },
      payload: { username: 'agent3_denied', password: 'AgentPassword3' },
    });
    assert.equal(ag2MkSub.statusCode, 403);
  });

  it('11. 审计回归：事务容错(C1)、价格与撤权级联(C2)、试用资源隔离与单次令牌(H3)、代理越界(H4/H5/H6)与重放防护(M5)', async () => {
    // C1: 嵌套事务抛错回滚后，外层及后续新事务必须仍可正常写入
    assert.throws(() => {
      transaction(() => {
        transaction(() => {
          throw new Error('inner boom');
        });
      });
    }, /inner boom/);
    const afterTx = transaction(() => {
      db.prepare("INSERT OR REPLACE INTO settings (key, value, updated_at) VALUES ('_tx_probe', 'ok', ?)").run(Date.now());
      return db.prepare("SELECT value FROM settings WHERE key = '_tx_probe'").get() as { value: string };
    });
    assert.equal(afterTx.value, 'ok');

    // 获取 agent1 与 agent2 信息及月卡 ID
    const agList = await app.inject({
      method: 'GET',
      url: '/console/api/agents',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const ag1 = agList.json().data.items.find((a: any) => a.username === 'agent1');
    const ag2 = agList.json().data.items.find((a: any) => a.username === 'agent2');
    assert.ok(ag1 && ag2);
    const cts = (
      await app.inject({
        method: 'GET',
        url: '/console/api/apps/demo/card-types',
        headers: { authorization: `Bearer ${adminToken}` },
      })
    ).json().data;
    const monthCt = cts.find((c: any) => c.name === '月卡');

    // H4: 管理员封禁 agent2 名下卡密后，上级 agent1（虽有 ban 权限）不能越权解封管理员封禁的卡密
    const ag2Cards = (
      await app.inject({
        method: 'GET',
        url: `/console/api/cards?owner_agent_id=${ag2.id}`,
        headers: { authorization: `Bearer ${adminToken}` },
      })
    ).json().data.items;
    assert.ok(ag2Cards.length >= 1);
    const targetCardId = ag2Cards[0].id as number;

    const adminBan = await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [targetCardId, targetCardId], action: 'ban', ban_reason: 'admin_policy' },
    });
    assert.equal(adminBan.statusCode, 200);
    assert.equal(adminBan.json().data.affected, 1); // H4: ids 自动去重

    const ag1Login = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'agent1', password: 'AgentPassword1' },
    });
    const ag1Token = ag1Login.json().data.token;

    // agent1 没有 freeze 权限，尝试 ban_freeze: true 必须被 403 拒绝
    const ag1BanFreeze = await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${ag1Token}` },
      payload: { ids: [targetCardId], action: 'ban', ban_hours: 1, ban_freeze: true },
    });
    assert.equal(ag1BanFreeze.statusCode, 403);

    // agent1 尝试解封管理员封禁的卡密 -> affected = 0
    const ag1UnbanAdmin = await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${ag1Token}` },
      payload: { ids: [targetCardId], action: 'unban' },
    });
    assert.equal(ag1UnbanAdmin.statusCode, 200);
    assert.equal(ag1UnbanAdmin.json().data.affected, 0);

    // C2: 管理员将 agent1 月卡拿货价从 3000 涨到 4500 -> 下级 agent2 自动从 3500 级联抬高至 4500
    const raiseRes = await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { perms: [{ card_type_id: monthCt.id, price: 4500 }] },
    });
    assert.equal(raiseRes.statusCode, 200, raiseRes.body);
    const agAfterRaise = (
      await app.inject({ method: 'GET', url: '/console/api/agents', headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data.items.find((a: any) => a.id === ag2.id);
    assert.equal(agAfterRaise.perms.find((p: any) => p.card_type_id === monthCt.id).effective_price, 4500);

    // C2: 管理员撤销 agent1 的月卡授权 -> 下级 agent2 同步失去授权，制卡返回 403
    const revokeRes = await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { perms: [] },
    });
    assert.equal(revokeRes.statusCode, 200);
    const ag2Login = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'agent2', password: 'AgentPassword2' },
    });
    const ag2Token = ag2Login.json().data.token;
    const makeDenied = await app.inject({
      method: 'POST',
      url: '/console/api/cards/make',
      headers: { authorization: `Bearer ${ag2Token}` },
      payload: { card_type_id: monthCt.id, count: 1 },
    });
    assert.equal(makeDenied.statusCode, 403);

    // H4: 管理员冻结上级 agent1 -> 下级 agent2 请求立刻被 403 拦截
    const freezeAg1 = await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { status: 'frozen' },
    });
    assert.equal(freezeAg1.statusCode, 200);
    const ag2Blocked = await app.inject({
      method: 'GET',
      url: '/console/api/dashboard',
      headers: { authorization: `Bearer ${ag2Token}` },
    });
    assert.equal(ag2Blocked.statusCode, 403);

    // H5: importCards 拒绝跨应用 card_type_id
    const app2 = await app.inject({
      method: 'POST',
      url: '/console/api/apps',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'app2', name: 'Second App' },
    });
    assert.equal(app2.statusCode, 200);
    const crossImport = await app.inject({
      method: 'POST',
      url: '/console/api/cards/import',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'app2', card_type_id: monthCt.id, keys: ['CROSS-APP-CARD-0001'] },
    });
    assert.equal(crossImport.statusCode, 400);

    // H3: 试用会话不能列出/下载付费资源，且正式下载令牌单次消费；HWID 加黑后立即踢出并拒绝 /vars
    const trialRes = await v2Call('/api/v1/trial', 'demo', demoPub, { hwid: 'HWID-TRIAL-SEC-1', version: '1.0.0' });
    assert.equal(trialRes.code, E.OK);
    const trialTok = trialRes.data.token as string;
    const trialList = await v2Call('/api/v1/resources', 'demo', demoPub, {}, trialTok);
    assert.equal(trialList.data.resources.length, 0);
    const trialDlTok = await v2Call('/api/v1/resource-token', 'demo', demoPub, { name: 'sample.bin' }, trialTok);
    assert.equal(trialDlTok.code, E.RESOURCE_NOT_FOUND);

    // 正式卡登录申请单次下载令牌：第 1 次 200（含 X-Content-SHA256），第 2 次 404
    const paidLogin = await v2Call('/api/v1/login', 'demo', demoPub, { card_key: demoCard, hwid: 'HWID-PAID-SEC-1', version: '1.0.0' });
    assert.equal(paidLogin.code, E.OK);
    const paidTok = paidLogin.data.token as string;
    const rt = await v2Call('/api/v1/resource-token', 'demo', demoPub, { name: 'sample.bin' }, paidTok);
    assert.equal(rt.code, E.OK);
    assert.equal(rt.data.sha256.length, 64);
    const dl1 = await app.inject({ method: 'GET', url: rt.data.url });
    assert.equal(dl1.statusCode, 200);
    assert.equal(dl1.headers['x-content-sha256'], rt.data.sha256);
    const dl2 = await app.inject({ method: 'GET', url: rt.data.url });
    assert.equal(dl2.statusCode, 404);

    // M5: 写接口重复 X-Nonce 拦截
    const fixedNonce = 'REPLAY_TEST_NONCE_12345';
    const r1 = await app.inject({
      method: 'POST',
      url: '/api/v1/consume-points',
      headers: { 'x-app-id': 'demo', 'x-nonce': fixedNonce, authorization: `Bearer ${paidTok}` },
      payload: { amount: 1, reason: 'once' },
    });
    assert.equal(JSON.parse(r1.body).code, E.OK);
    const r2 = await app.inject({
      method: 'POST',
      url: '/api/v1/consume-points',
      headers: { 'x-app-id': 'demo', 'x-nonce': fixedNonce, authorization: `Bearer ${paidTok}` },
      payload: { amount: 1, reason: 'replay' },
    });
    assert.equal(JSON.parse(r2.body).code, E.BAD_REQUEST);

    // H3: 将试用设备 HWID 加入黑名单 -> 会话立即失效
    const blAdd = await app.inject({
      method: 'POST',
      url: '/console/api/blacklist',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', list: 'black', type: 'hwid', value: 'HWID-TRIAL-SEC-1' },
    });
    assert.equal(blAdd.statusCode, 200);
    const varsAfterBl = await v2Call('/api/v1/vars', 'demo', demoPub, {}, trialTok);
    assert.equal(varsAfterBl.code, E.BLACKLISTED);
  });

  it('12. 公告中心：全应用客户端公告总览、定时窗口校验与代理生效公告拉取', async () => {
    const now = Date.now();
    // 1. 倒置定时窗口（start_at >= end_at）应被 400 拒绝
    const badClientAnn = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/announcements',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { title: '非法时间', start_at: now + 3600_000, end_at: now + 1000 },
    });
    assert.equal(badClientAnn.statusCode, 400);

    const badAgentNotice = await app.inject({
      method: 'POST',
      url: '/console/api/agent-notices',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { title: '非法代理公告时间', start_at: now + 3600_000, end_at: now + 1000 },
    });
    assert.equal(badAgentNotice.statusCode, 400);

    // 2. 为 app2 创建一条客户端公告，验证 GET /console/api/announcements 返回跨应用列表且带 app_name
    const app2Ann = await app.inject({
      method: 'POST',
      url: '/console/api/apps/app2/announcements',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { title: 'App2 强弹窗通知', content: '升级提示', type: 'popup', sort: 1, start_at: now - 60_000, end_at: now + 3600_000 },
    });
    assert.equal(app2Ann.statusCode, 200);

    const allAnns = await app.inject({
      method: 'GET',
      url: '/console/api/announcements',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(allAnns.statusCode, 200);
    const items = allAnns.json().data as any[];
    assert.ok(items.some((a) => a.app_id === 'demo' && a.app_name));
    assert.ok(items.some((a) => a.app_id === 'app2' && a.app_name === 'Second App' && a.type === 'popup'));

    // 3. 创建 1 条生效中强弹窗代理公告 + 1 条未来待生效代理公告，验证 /agent-notices/active 仅返回生效中条目
    const liveNotice = await app.inject({
      method: 'POST',
      url: '/console/api/agent-notices',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { title: '节前备货提醒', content: '请提前充值', type: 'popup', enabled: true, sort: 0, start_at: now - 60_000, end_at: now + 3600_000 },
    });
    assert.equal(liveNotice.statusCode, 200);

    const futureNotice = await app.inject({
      method: 'POST',
      url: '/console/api/agent-notices',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { title: '未来定时公告', content: '尚未到点', type: 'info', enabled: true, sort: 1, start_at: now + 3600_000, end_at: now + 7200_000 },
    });
    assert.equal(futureNotice.statusCode, 200);

    // 恢复 agent1 状态并由代理拉取生效公告
    const agList = (await app.inject({ method: 'GET', url: '/console/api/agents', headers: { authorization: `Bearer ${adminToken}` } })).json().data.items;
    const ag1 = agList.find((a: any) => a.username === 'agent1');
    await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { status: 'enabled' },
    });
    const ag1Login = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'agent1', password: 'AgentPassword1' },
    });
    const ag1Token = ag1Login.json().data.token;
    const activeNoticesRes = await app.inject({
      method: 'GET',
      url: '/console/api/agent-notices/active',
      headers: { authorization: `Bearer ${ag1Token}` },
    });
    assert.equal(activeNoticesRes.statusCode, 200);
    const activeNotices = activeNoticesRes.json().data as any[];
    assert.ok(activeNotices.some((n) => n.title === '节前备货提醒' && n.type === 'popup'));
    assert.ok(!activeNotices.some((n) => n.title === '未来定时公告'));
  });

  it('13. 全面审计回归：应用冻结/封禁状态机、永久卡赠点、版本下限、风控与平台日志、代理到期级联与防错校验', async () => {
    const app2Info = (
      await app.inject({ method: 'GET', url: '/console/api/apps/app2', headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data;
    const app2Pub = app2Info.sign_pub as string;

    // 1. 生成两张时长卡测试：应用冻结 + 封禁 -> 应用解冻 -> 解封（无僵尸冻结），以及应用冻结期间手动解冻 -> 转为 frozen_by='app'
    const app2Cts = (
      await app.inject({ method: 'GET', url: '/console/api/apps/app2/card-types', headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data;
    const monthCt2 = app2Cts.find((c: any) => c.duration_seconds !== null) ?? app2Cts[0];
    const genRes = await app.inject({
      method: 'POST',
      url: '/console/api/cards/generate',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'app2', card_type_id: monthCt2.id, count: 2 },
    });
    assert.equal(genRes.statusCode, 200);
    const [keyA, keyB] = genRes.json().data.cards as [string, string];

    const loginA = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: keyA, hwid: 'HWID-A2-1', version: '1.0.0' });
    assert.equal(loginA.code, E.OK);
    const loginB = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: keyB, hwid: 'HWID-A2-2', version: '1.0.0' });
    assert.equal(loginB.code, E.OK);

    const listA2 = (
      await app.inject({ method: 'GET', url: '/console/api/cards?app_id=app2', headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data.items;
    const cardA = listA2.find((c: any) => c.card_key === keyA);
    const cardB = listA2.find((c: any) => c.card_key === keyB);

    // 手动冻结 B，再全局冻结 app2
    await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [cardB.id], action: 'freeze' },
    });
    await app.inject({ method: 'POST', url: '/console/api/apps/app2/freeze', headers: { authorization: `Bearer ${adminToken}` } });

    // 应用冻结期间：封禁 A（不开启 ban_freeze）+ 手动解冻 B
    await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [cardA.id], action: 'ban', ban_reason: 'audit_test' },
    });
    await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [cardB.id], action: 'unfreeze' },
    });

    // 验证 B 在应用冻结期间手动解冻后自动转入 frozen_by='app'（仍不可登录）
    const detailBWhileAppFrozen = (
      await app.inject({ method: 'GET', url: `/console/api/cards/${cardB.id}`, headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data;
    assert.equal(detailBWhileAppFrozen.frozen_by, 'app');

    // 解冻 app2 -> B 恢复 active；再解封 A -> A 无僵尸 frozen_by，可直接登录
    await app.inject({ method: 'POST', url: '/console/api/apps/app2/unfreeze', headers: { authorization: `Bearer ${adminToken}` } });
    await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [cardA.id], action: 'unban' },
    });
    const detailAAfter = (
      await app.inject({ method: 'GET', url: `/console/api/cards/${cardA.id}`, headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data;
    assert.equal(detailAAfter.frozen_by, null);
    assert.equal(detailAAfter.display_status, 'active');
    const reloginA = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: keyA, hwid: 'HWID-A2-1', version: '1.0.0' });
    assert.equal(reloginA.code, E.OK);
    const reloginB = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: keyB, hwid: 'HWID-A2-2', version: '1.0.0' });
    assert.equal(reloginB.code, E.OK);

    // 2. 永久卡额外赠点并扣完至 0 -> 仍可正常心跳与重新登录（不被误判纯点卡耗尽）
    const permCt = (
      await app.inject({
        method: 'POST',
        url: '/console/api/apps/app2/card-types',
        headers: { authorization: `Bearer ${adminToken}` },
        payload: { name: '永久VIP', duration_seconds: null, points: 0, price: 9900, max_devices: 1 },
      })
    ).json().data;
    const permGen = await app.inject({
      method: 'POST',
      url: '/console/api/cards/generate',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'app2', card_type_id: permCt.id, count: 1 },
    });
    const permKey = permGen.json().data.cards[0] as string;
    const permLogin = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: permKey, hwid: 'HWID-PERM-1', version: '1.0.0' });
    assert.equal(permLogin.code, E.OK);
    const permTok = permLogin.data.token as string;
    const permCard = (
      await app.inject({ method: 'GET', url: `/console/api/cards?app_id=app2&q=${encodeURIComponent(permKey)}`, headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data.items[0];
    await app.inject({
      method: 'POST',
      url: '/console/api/cards/batch',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [permCard.id], action: 'add_points', delta_points: 2 },
    });
    const consumeRes = await v2Call('/api/v1/consume-points', 'app2', app2Pub, { amount: 2, reason: 'use_bonus' }, permTok);
    assert.equal(consumeRes.code, E.OK);
    assert.equal(consumeRes.data.points, 0);
    const permHb = await v2Call('/api/v1/heartbeat', 'app2', app2Pub, {}, permTok);
    assert.equal(permHb.code, E.OK);
    const permRelogin = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: permKey, hwid: 'HWID-PERM-1', version: '1.0.0' });
    assert.equal(permRelogin.code, E.OK);

    // 3. min_version 拒绝空 version 绕过
    await app.inject({
      method: 'PUT',
      url: '/console/api/apps/app2',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { min_version: '2.0.0' },
    });
    const emptyVerLogin = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: permKey, hwid: 'HWID-PERM-1', version: '' });
    assert.equal(emptyVerLogin.code, E.VERSION_TOO_LOW);
    const okVerLogin = await v2Call('/api/v1/login', 'app2', app2Pub, { card_key: permKey, hwid: 'HWID-PERM-1', version: '2.0.0' });
    assert.equal(okVerLogin.code, E.OK);
    const okTok = okVerLogin.data.token as string;
    await app.inject({
      method: 'PUT',
      url: '/console/api/apps/app2',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { min_version: '' },
    });

    // 4. 云函数日限审计(func_limit) + 重名更新 400 + 风控 7 日聚合 + 平台级审计日志与导出
    const fn1 = (
      await app.inject({
        method: 'POST',
        url: '/console/api/apps/app2/functions',
        headers: { authorization: `Bearer ${adminToken}` },
        payload: { name: 'limit_fn', code: 'function main() { return { ok: true }; }', daily_limit: 1 },
      })
    ).json().data;
    assert.ok(fn1.id);
    const fn2 = (
      await app.inject({
        method: 'POST',
        url: '/console/api/apps/app2/functions',
        headers: { authorization: `Bearer ${adminToken}` },
        payload: { name: 'other_fn', code: 'function main() { return 1; }' },
      })
    ).json().data;
    const dupFn = await app.inject({
      method: 'PUT',
      url: `/console/api/functions/${fn2.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { name: 'limit_fn' },
    });
    assert.equal(dupFn.statusCode, 400);

    const call1 = await v2Call('/api/v1/call', 'app2', app2Pub, { name: 'limit_fn' }, okTok);
    assert.equal(call1.code, E.OK);
    const call2 = await v2Call('/api/v1/call', 'app2', app2Pub, { name: 'limit_fn' }, okTok);
    assert.equal(call2.code, E.FUNC_LIMIT);

    const funcLimitLogs = await app.inject({
      method: 'GET',
      url: '/console/api/logs?action=func_limit',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(funcLimitLogs.statusCode, 200);
    assert.ok(funcLimitLogs.json().data.items.some((l: any) => l.action === 'func_limit'));

    const riskRes = await app.inject({
      method: 'GET',
      url: '/console/api/risk-events',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(riskRes.statusCode, 200);
    const riskData = riskRes.json().data;
    assert.equal(riskData.daily.length, 7);
    assert.ok(riskData.daily.reduce((s: number, d: any) => s + d.count, 0) >= 1);

    const platformLogs = await app.inject({
      method: 'GET',
      url: '/console/api/logs?app_id=__platform__',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(platformLogs.statusCode, 200);
    assert.ok(platformLogs.json().data.items.length >= 1);
    assert.ok(platformLogs.json().data.items.every((l: any) => l.app_id === null));

    const exportCsv = await app.inject({
      method: 'GET',
      url: '/console/api/logs/export?app_id=__platform__&q=super',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(exportCsv.statusCode, 200);
    assert.ok(exportCsv.body.includes('super'));

    // 5. 代理到期级联下推 + 余额>0 禁止删除 + L1 委派下级名额给 L2
    const agList = (
      await app.inject({ method: 'GET', url: '/console/api/agents', headers: { authorization: `Bearer ${adminToken}` } })
    ).json().data.items;
    const ag1 = agList.find((a: any) => a.username === 'agent1');
    const ag2 = agList.find((a: any) => a.username === 'agent2');

    // 先给 agent1 设置有效期 -> 自动级联收紧 agent2.expire_at
    const parentExp = Date.now() + 86400_000;
    const setExp = await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { expire_at: parentExp, max_sub_agents: 5, caps: ['ban', 'unbind', 'freeze', 'sub_agent'] },
    });
    assert.equal(setExp.statusCode, 200);

    // L1 代理登录并委派 max_sub_agents=3 给直属 L2 下级 agent2（不会因 expire_at 死锁报错）
    const ag1Tok = (
      await app.inject({
        method: 'POST',
        url: '/console/api/auth/login',
        payload: { username: 'agent1', password: 'AgentPassword1' },
      })
    ).json().data.token;
    const delegateSub = await app.inject({
      method: 'PUT',
      url: `/console/api/agents/${ag2.id}`,
      headers: { authorization: `Bearer ${ag1Tok}` },
      payload: { caps: ['sub_agent'], max_sub_agents: 3 },
    });
    assert.equal(delegateSub.statusCode, 200, delegateSub.body);
    assert.equal(delegateSub.json().data.max_sub_agents, 3);
    assert.equal(delegateSub.json().data.expire_at, parentExp);

    // 余额 > 0 的代理不可删除
    const delWithBal = await app.inject({
      method: 'DELETE',
      url: `/console/api/agents/${ag1.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(delWithBal.statusCode, 400);

    // 6. 不存在卡密写 KV 返回 404（非 500）& 非 GET 未知路径返回 JSON 404（非 SPA HTML）
    const missingKv = await app.inject({
      method: 'POST',
      url: '/console/api/cards/999999/data',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { key: 'k', value: 'v' },
    });
    assert.equal(missingKv.statusCode, 404);

    const unknownPost = await app.inject({ method: 'POST', url: '/unknown/nonexistent-endpoint', payload: {} });
    assert.equal(unknownPost.statusCode, 404);
    assert.equal(unknownPost.json().code, 404);
  });

  it('14. 统一风控事件处置闭环：白名单联动/回退、拉黑设备、封禁卡密、手动处理/忽略/重开与状态筛选', async () => {
    const baselineHash = '1'.repeat(64);
    const blockedHash = 'e'.repeat(64);

    // 1. 先登记一条基线白名单指纹并开启强制校验
    const baseAdd = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: baselineHash, version: '1.0.0', note: 'base' },
    });
    assert.equal(baseAdd.statusCode, 200);

    const setEnforce = await app.inject({
      method: 'PUT',
      url: '/console/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { integrity_mode: 'enforce' },
    });
    assert.equal(setEnforce.statusCode, 200);

    // 2. 用未登记的 blockedHash 连续触发 2 次 integrity_fail
    for (let i = 0; i < 2; i += 1) {
      const failRes = await v2Call('/api/v1/trial', 'demo', demoPub, {
        hwid: `HWID-INT-SYNC-${i}`,
        version: '1.0.0',
        binary_hash: blockedHash,
      });
      assert.equal(failRes.code, E.INTEGRITY_FAILED);
    }

    // 3. 加白前：status=open 中包含这 2 条事件，resolution=''
    const beforeRisks = await app.inject({
      method: 'GET',
      url: '/console/api/risk-events?app_id=demo&status=open&pageSize=30',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const beforeMatches = beforeRisks
      .json()
      .data.items.filter((it: any) => it.action === 'integrity_fail' && String(it.detail).includes(blockedHash));
    assert.equal(beforeMatches.length, 2);
    assert.ok(beforeMatches.every((it: any) => it.resolution === '' && it.resolution_action === ''));

    // 4. 加入白名单 -> 返回 resolved_events=2 且自动将那 2 条更新为 resolved / whitelist_hash
    const addRes = await app.inject({
      method: 'POST',
      url: '/console/api/apps/demo/hashes',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { sha256: blockedHash, version: '1.0.1', note: 'from event' },
    });
    assert.equal(addRes.statusCode, 200);
    const added = addRes.json().data;
    assert.equal(added.resolved_events, 2);

    const afterRisks = await app.inject({
      method: 'GET',
      url: '/console/api/risk-events?app_id=demo&status=resolved&pageSize=30',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const afterData = afterRisks.json().data;
    assert.ok(afterData.resolved_count >= 2);
    const afterMatches = afterData.items.filter(
      (it: any) => it.action === 'integrity_fail' && String(it.detail).includes(blockedHash),
    );
    assert.equal(afterMatches.length, 2);
    for (const it of afterMatches) {
      assert.equal(it.resolution, 'resolved');
      assert.equal(it.resolution_action, 'whitelist_hash');
      assert.equal(it.resolution_by, 'super');
      assert.ok(it.resolution_at > 0);
    }

    // 5. 移除该白名单指纹 -> 自动回退为待处理 (resolution='')
    const delRes = await app.inject({
      method: 'DELETE',
      url: `/console/api/hashes/${added.id}`,
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(delRes.statusCode, 200);

    const revertedRisks = await app.inject({
      method: 'GET',
      url: '/console/api/risk-events?app_id=demo&status=open&pageSize=30',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    const revertedMatches = revertedRisks
      .json()
      .data.items.filter((it: any) => it.action === 'integrity_fail' && String(it.detail).includes(blockedHash));
    assert.equal(revertedMatches.length, 2);
    assert.ok(revertedMatches.every((it: any) => it.resolution === ''));

    // 6. 统一处置接口：忽略 -> 重开 -> 标记已处理 -> 拉黑设备 -> 封禁卡密
    const firstId = revertedMatches[0].id as number;
    const ign = await app.inject({
      method: 'POST',
      url: `/console/api/risk-events/${firstId}/resolve`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { action: 'ignore' },
    });
    assert.equal(ign.statusCode, 200);
    assert.equal(ign.json().data.event.resolution, 'ignored');
    assert.equal(ign.json().data.event.resolution_action, 'ignore');

    const reopen = await app.inject({
      method: 'POST',
      url: `/console/api/risk-events/${firstId}/resolve`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { action: 'reopen' },
    });
    assert.equal(reopen.statusCode, 200);
    assert.equal(reopen.json().data.event.resolution, '');

    const manual = await app.inject({
      method: 'POST',
      url: `/console/api/risk-events/${firstId}/resolve`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { action: 'resolve' },
    });
    assert.equal(manual.statusCode, 200);
    assert.equal(manual.json().data.event.resolution, 'resolved');
    assert.equal(manual.json().data.event.resolution_action, 'manual');

    // 客户端告警事件 -> 一键拉黑设备自动入黑名单并归档同设备全部待处理事件
    const warnInsert = db
      .prepare("INSERT INTO logs (app_id, action, ip, detail, operator_type, created_at) VALUES ('demo','client_warn','198.51.100.77', ?, 'client', ?)")
      .run(JSON.stringify({ hwid: 'HWID-DISPOSE-99', reason: 'mcp_pipe', detail: 'test' }), Date.now());
    const warnId = Number(warnInsert.lastInsertRowid);
    const blHwid = await app.inject({
      method: 'POST',
      url: `/console/api/risk-events/${warnId}/resolve`,
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { action: 'blacklist_hwid' },
    });
    assert.equal(blHwid.statusCode, 200);
    assert.equal(blHwid.json().data.event.resolution, 'resolved');
    assert.equal(blHwid.json().data.event.resolution_action, 'blacklist_hwid');

    // 还原 integrity_mode
    await app.inject({
      method: 'PUT',
      url: '/console/api/apps/demo',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { integrity_mode: 'off' },
    });
  });

  it('15. 审计日志清理：预览统计、按天数清理、仅清理已处置风控事件、勾选批量删除与只读越权拦截', async () => {
    // 1. 权限校验：只读管理员 viewer 禁止清理日志（403）
    const vLogin = await app.inject({
      method: 'POST',
      url: '/console/api/auth/login',
      payload: { username: 'viewer1', password: 'ViewerPassword1' },
    });
    assert.equal(vLogin.statusCode, 200);
    const viewerToken = vLogin.json().data.token;
    const denied = await app.inject({
      method: 'POST',
      url: '/console/api/logs/cleanup',
      headers: { authorization: `Bearer ${viewerToken}` },
      payload: { older_than_days: 30, dry_run: true },
    });
    assert.equal(denied.statusCode, 403);

    // 2. 插入 2 条 45 天前的旧日志用于测试 dry_run 与 older_than_days=30
    const oldTs = Date.now() - 45 * 86400_000;
    const r1 = db
      .prepare("INSERT INTO logs (app_id, action, operator_type, operator_name, detail, created_at) VALUES ('demo','login_fail','client','', '{\"reason\":\"old_probe_1\"}', ?)")
      .run(oldTs);
    const r2 = db
      .prepare("INSERT INTO logs (app_id, action, operator_type, operator_name, detail, created_at) VALUES ('demo','login_fail','client','', '{\"reason\":\"old_probe_2\"}', ?)")
      .run(oldTs);
    assert.ok(Number(r1.lastInsertRowid) > 0 && Number(r2.lastInsertRowid) > 0);

    const previewOld = await app.inject({
      method: 'POST',
      url: '/console/api/logs/cleanup',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', action: 'login_fail', older_than_days: 30, dry_run: true },
    });
    assert.equal(previewOld.statusCode, 200);
    assert.equal(previewOld.json().data.matched, 2);
    assert.equal(previewOld.json().data.deleted, 0);

    const execOld = await app.inject({
      method: 'POST',
      url: '/console/api/logs/cleanup',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', action: 'login_fail', older_than_days: 30 },
    });
    assert.equal(execOld.statusCode, 200);
    assert.equal(execOld.json().data.deleted, 2);

    // 3. 测试仅清理「已处置 / 已忽略」的风控事件（保留待处理风控事件）
    const resolvedLog = db
      .prepare("INSERT INTO logs (app_id, action, operator_type, detail, resolution, resolution_action, resolution_by, resolution_at, created_at) VALUES ('demo','client_warn','client', ?, 'resolved', 'manual', 'super', ?, ?)")
      .run(JSON.stringify({ reason: 'probe_done', hwid: 'H1' }), Date.now(), Date.now());
    const openLog = db
      .prepare("INSERT INTO logs (app_id, action, operator_type, detail, created_at) VALUES ('demo','client_warn','client', ?, ?)")
      .run(JSON.stringify({ reason: 'probe_open', hwid: 'H2' }), Date.now());
    const resolvedLogId = Number(resolvedLog.lastInsertRowid);
    const openLogId = Number(openLog.lastInsertRowid);

    const resCleanup = await app.inject({
      method: 'POST',
      url: '/console/api/logs/cleanup',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { app_id: 'demo', resolved_only: true, older_than_days: 0 },
    });
    assert.equal(resCleanup.statusCode, 200);
    assert.ok(resCleanup.json().data.deleted >= 1);
    assert.equal(db.prepare('SELECT id FROM logs WHERE id = ?').get(resolvedLogId), undefined);
    assert.ok(db.prepare('SELECT id FROM logs WHERE id = ?').get(openLogId));

    // 4. 按勾选 ID 批量删除
    const byIds = await app.inject({
      method: 'POST',
      url: '/console/api/logs/cleanup',
      headers: { authorization: `Bearer ${adminToken}` },
      payload: { ids: [openLogId] },
    });
    assert.equal(byIds.statusCode, 200);
    assert.equal(byIds.json().data.deleted, 1);
    assert.equal(db.prepare('SELECT id FROM logs WHERE id = ?').get(openLogId), undefined);

    // 5. 验证日志中心三分互斥分类（audit / client / risk）与精确计数 + 时间范围/来源筛选
    const allLogsRes = await app.inject({
      method: 'GET',
      url: '/console/api/logs?pageSize=5',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(allLogsRes.statusCode, 200);
    const allData = allLogsRes.json().data;
    assert.equal(
      allData.counts.audit + allData.counts.client + allData.counts.risk,
      allData.total,
      'audit + client + risk must partition all logs',
    );

    const auditOnly = await app.inject({
      method: 'GET',
      url: '/console/api/logs?category=audit&operator_type=admin&pageSize=20',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(auditOnly.statusCode, 200);
    assert.ok(auditOnly.json().data.items.length > 0);
    assert.ok(auditOnly.json().data.items.every((it: any) => it.operator_type === 'admin'));

    const clientOnly = await app.inject({
      method: 'GET',
      url: '/console/api/logs?category=client&pageSize=20',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(clientOnly.statusCode, 200);
    assert.ok(clientOnly.json().data.items.every((it: any) => it.operator_type === 'client'));

    const riskOnly = await app.inject({
      method: 'GET',
      url: '/console/api/logs?category=risk&status=open&pageSize=20',
      headers: { authorization: `Bearer ${adminToken}` },
    });
    assert.equal(riskOnly.statusCode, 200);
    assert.ok(riskOnly.json().data.items.every((it: any) => it.resolution === ''));
  });
});
