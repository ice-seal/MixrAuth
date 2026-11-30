/**
 * 默认演示应用 `demo` 一键预置（幂等）：
 * 开发者安装完成后，无需手动创建卡密/云函数/变量/资源，直接复制 4 行 C++ 常量即可跑通全部 SDK 演示流程。
 */
import { count, one, run, transaction } from '../../db/index.js';
import type { CardTypeRow, Operator } from '../../db/types.js';
import { getApp, setVar, SYSTEM_OP } from '../../core/audit.js';
import { createApp, saveAnnouncement } from '../apps/service.js';
import { putResource } from '../apps/resources.js';
import { createCardType, generateCards } from '../cards/service.js';

export interface DemoSeedSummary {
  app_id: string;
  name: string;
  sign_pub: string;
  demo_card: string;
  month_card: string;
  functions: string[];
  resource: string;
}

const FN_ADD = `function main(params, ctx) {
  const a = Number(params.a) || 0;
  const b = Number(params.b) || 0;
  return {
    sum: a + b,
    card: ctx.cardKey,
    greeting: ctx.vars.hello || 'Hello MixrAuth',
    server_now: ctx.now,
  };
}`;

const FN_QUOTE = `function main(params, ctx) {
  const symbol = String(params.symbol || 'MIXRAUTH').toUpperCase();
  const sig = ctx.hmacSha256(ctx.appId, symbol + ':' + ctx.cardKey);
  return {
    symbol,
    token: sig.slice(0, 16),
    points_left: ctx.points,
    api_url: ctx.vars.api_url || '',
  };
}`;

export function seedDemoApp(op: Operator = SYSTEM_OP, ip?: string): DemoSeedSummary {
  const appId = 'demo';
  const existing = getApp(appId);

  if (!existing) {
    createApp(
      {
        app_id: appId,
        name: '演示应用 (SDK 开箱测试)',
        latest_version: '1.0.0',
        heartbeat_interval: 30,
        allow_multi_login: false,
        max_unbinds: 10,
        unbind_deduct_hours: 2,
        trial_enabled: true,
        trial_seconds: 86400,
        integrity_mode: 'off',
      },
      op,
      ip,
    );
  }

  let demoCard = '';
  let monthCard = '';

  transaction(() => {
    // 1. 演示点卡（100 点 + 30 天，2 次免费解绑/30天）
    let demoCt = one<CardTypeRow>("SELECT * FROM card_types WHERE app_id = ? AND name = '演示体验卡(100点)'", appId);
    if (!demoCt) {
      demoCt = createCardType(
        appId,
        {
          name: '演示体验卡(100点)',
          duration_seconds: 30 * 86400,
          price: 0,
          agent_allowed: true,
          enabled: true,
          sort: 1,
          max_devices: 2,
          prefix: 'DEMO',
          free_unbinds: 2,
          free_unbind_period_days: 30,
          points: 100,
        },
        op,
        ip,
      );
    }

    const existingDemo = one<{ card_key: string }>(
      "SELECT card_key FROM cards WHERE app_id = ? AND card_key LIKE 'DEMO-%' ORDER BY id ASC LIMIT 1",
      appId,
    );
    if (existingDemo) {
      demoCard = existingDemo.card_key;
    } else {
      const gen = generateCards({ app_id: appId, card_type_id: demoCt.id, count: 1, note: '安装预置：SDK 演示卡（100点+30天）' }, op, ip);
      demoCard = gen.cards[0]!;
    }

    const monthCt = one<CardTypeRow>("SELECT * FROM card_types WHERE app_id = ? AND name = '月卡'", appId);
    const existingMonth = one<{ card_key: string }>(
      "SELECT card_key FROM cards WHERE app_id = ? AND card_type = '月卡' ORDER BY id ASC LIMIT 1",
      appId,
    );
    if (existingMonth) {
      monthCard = existingMonth.card_key;
    } else if (monthCt) {
      const gen = generateCards({ app_id: appId, card_type_id: monthCt.id, count: 1, note: '安装预置：月卡测试' }, op, ip);
      monthCard = gen.cards[0]!;
    }

    // 2. 远程变量
    setVar(appId, { key: 'hello', value: '欢迎使用 MixrAuth！', remark: '演示问候语（试用可见）', start_at: null, trial_visible: true });
    setVar(appId, { key: 'api_url', value: 'https://api.mixrnet.com/v1', remark: '演示业务接口地址', start_at: null, trial_visible: false });
    setVar(appId, {
      key: 'catalog',
      value: JSON.stringify({ tier: 'pro', features: ['cloud_fn', 'resource', 'card_data'] }),
      remark: '演示 JSON 远程配置',
      start_at: null,
      trial_visible: true,
    });

    // 3. 示例云函数（add_fn 免费 + quote 扣 1 点）
    const now = Date.now();
    run(
      `INSERT INTO cloud_functions (app_id, name, code, enabled, timeout_ms, daily_limit, cost, remark, created_at, updated_at)
       VALUES (?,?,?,1,1000,0,0,'演示云函数：两数相加并返回服务端变量',?,?)
       ON CONFLICT(app_id, name) DO NOTHING`,
      appId,
      'add_fn',
      FN_ADD,
      now,
      now,
    );
    run(
      `INSERT INTO cloud_functions (app_id, name, code, enabled, timeout_ms, daily_limit, cost, remark, created_at, updated_at)
       VALUES (?,?,?,1,1000,100,1,'演示收费云函数：每次调用扣 1 点并返回 HMAC 令牌',?,?)
       ON CONFLICT(app_id, name) DO NOTHING`,
      appId,
      'quote',
      FN_QUOTE,
      now,
      now,
    );

    // 4. 欢迎公告
    if (count('SELECT COUNT(*) AS c FROM announcements WHERE app_id = ?', appId) === 0) {
      saveAnnouncement(
        appId,
        {
          title: '欢迎使用 MixrAuth 演示应用',
          content: '该应用由安装向导自动生成，已内置演示卡密、云函数、远程变量与示例资源文件，方便直接测试 C++ SDK。',
          type: 'info',
          enabled: true,
          sort: 1,
        },
        op,
        ip,
      );
    }

    // 5. 示例资源文件
    if (count("SELECT COUNT(*) AS c FROM resources WHERE app_id = ? AND name = 'sample.bin'", appId) === 0) {
      const sampleContent = Buffer.from(
        'MixrAuth demo resource payload — verified by MD5 and ECDSA P-256 signed download token.\n',
        'utf8',
      );
      putResource(appId, {
        name: 'sample.bin',
        filename: 'sample.bin',
        contentType: 'application/octet-stream',
        data: sampleContent,
        remark: '安装预置：SDK 资源下载与内存加载演示文件',
        enabled: true,
      });
    }
  });

  const appRow = getApp(appId)!;
  return {
    app_id: appId,
    name: appRow.name,
    sign_pub: appRow.sign_pub,
    demo_card: demoCard,
    month_card: monthCard,
    functions: ['add_fn', 'quote'],
    resource: 'sample.bin',
  };
}
