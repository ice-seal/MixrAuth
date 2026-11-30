# Design System: MixrAuth Precision Console

## 1. Visual Theme & Atmosphere
A restrained, architectural commercial licensing console inspired by **Linear**, **Vercel**, and **Stripe**. The atmosphere is clinical, machined, and ultra-legible — built for software authors and distribution agents managing mission-critical authorization keys, live heartbeat sessions, ECDSA P-256 cryptographic keys, cloud functions, and multi-tier agent balances.

- **Density:** Balanced Precision (`6/10`) — generous breathing room around page headers and section boundaries, paired with crisp, scannable tabular density inside data tables and metric strips.
- **Variance:** Controlled Asymmetric (`5/10`) — asymmetric 8/4 dashboard bento splits, right-side detail drawers for deep inspection, and split-screen authentication surfaces.
- **Motion:** Tactile & Restrained (`5/10`) — subtle 150ms–200ms hardware-accelerated `transform`/`opacity` transitions, crisp active press feedback, and soft live-pulse indicators for active online sessions.
- **Dual Theme Support:** First-class Light Mode ("Architectural Alabaster") and Dark Mode ("Obsidian Studio"), both anchored on strict single-hue cool neutrals with crisp `1px` hairline structural borders.

## 2. Color Palette & Roles

### Light Mode ("Architectural Alabaster")
- **Porcelain Mist** (`#F8F9FA`) — Primary workspace canvas background.
- **Fog Rail** (`#F3F4F6`) — Persistent left sidebar navigation surface, separated by a crisp hairline border.
- **Pure Alabaster** (`#FFFFFF`) — Elevated cards, tables, modals, slide-over drawers, and input fills.
- **Obsidian Slate** (`#111318`) — Primary headings, key numeric metrics, and high-contrast ink (never pure `#000000`).
- **Muted Graphite** (`#5C6470`) — Body copy, secondary labels, navigation links, and table descriptions.
- **Steel Ash** (`#8B929E`) — Section eyebrows, timestamps, placeholders, and disabled indicators.
- **Hairline Silver** (`#E4E6EB`) — 1px structural borders, table dividers, and card outlines.
- **Subtle Hover Tint** (`#F0F2F5`) — Table row hover and ghost button hover background.

### Dark Mode ("Obsidian Studio")
- **Deep Obsidian** (`#0B0C0F`) — Primary dark workspace canvas (off-black depth, never pure `#000000`).
- **Carbon Rail** (`#0F1115`) — Dark sidebar navigation rail.
- **Graphite Surface** (`#14161B`) — Dark elevated cards, data tables, and panels with subtle top-lit 1px borders (`rgba(255, 255, 255, 0.08)`).
- **Charcoal Lift** (`#1C1F26`) — Dark hover surfaces, active secondary pills, and code block containers.
- **Crisp Off-White** (`#F3F4F6`) — Primary dark-mode ink and headings.
- **Cool Silver** (`#9CA3AF`) — Secondary dark-mode body text and labels.
- **Slate Dim** (`#6B7280`) — Tertiary metadata, placeholders, and icons.

### Single Calibrated Brand Accent (Saturation < 80%)
- **Precision Cobalt** (`#2F5FD0`) — Single primary accent for primary CTAs, active focus rings, active tab indicators, and key links in Light Mode.
- **Precision Cobalt Hover** (`#264EB0`) — Hover/pressed state for primary buttons in Light Mode.
- **Luminous Cobalt** (`#4F7DF3`) — Calibrated primary accent in Dark Mode for high contrast on Obsidian surfaces.
- **Cobalt Wash** (`#EEF3FC` Light / `rgba(79, 125, 243, 0.14)` Dark) — Soft highlight background for active sidebar items, selected table rows, and focus rings.

### Functional Semantic Status Colors
- **Emerald Signal** (`#15803D` Light / `#34D399` Dark; wash `#ECFDF5`) — Active cards, live online heartbeat dots, agent balance, verified signatures.
- **Amber Ochre** (`#B45309` Light / `#FBBF24` Dark; wash `#FFFBEB`) — Maintenance mode, expiring soon, platform notices, warnings.
- **Arctic Blue** (`#0369A1` Light / `#38BDF8` Dark; wash `#F0F9FF`) — Frozen cards/apps, free trial sessions, informational badges.
- **Crimson Rose** (`#BE123C` Light / `#FB7185` Dark; wash `#FFF1F2`) — Banned cards, security risk events, destructive actions (delete/kick/ban).

## 3. Typography Rules
- **Display & UI Sans:** `Geist` paired with `"PingFang SC", "Noto Sans SC", "Microsoft YaHei", sans-serif` — geometric precision with tight tracking (`-0.02em`) on headings, weight-driven hierarchy (`600` semi-bold page titles at `20px`, `500` medium section headings at `14px`, `400` body at `13px–14px`).
- **Technical Monospace:** `JetBrains Mono` paired with `ui-monospace, monospace` — mandatory with `font-variant-numeric: tabular-nums` for all card keys (`DEMO-XXXX-XXXX-XXXX-XXXX`), HWIDs, ECDSA P-256 public keys, IP addresses, timestamps, monetary balances, remaining durations, and dashboard counters.
- **Typography Restraint:** Never use `Inter` or serif fonts. Never use oversized marketing display text inside console views.

## 4. Strict Component Geometry & Size Matrix (Zero Ad-Hoc Sizing)
Every interactive control, badge, card, and grid container across all 20 pages MUST adhere to this exact pixel-quantized size matrix so sibling controls and adjacent cards align cleanly on every axis.

### Control Height Scale (3 Strict Tiers Only)
- **`sm` (`28px` height, `6px` radius, `12px` font, `px-2.5`)** — Exclusively for inline table row actions (`冻结 / 封禁 / 详情 / 删除`), card-header secondary buttons (`复制代码`), and pagination controls.
- **`md` (`34px` height, `8px` radius, `13px` font, `px-3`)** — Universal standard for ALL toolbar buttons (`+ 生成卡密`, `批量导入`, `导出 CSV`, `刷新`), ALL search inputs, ALL `<select>` dropdowns, ALL segmented status filters, and ALL topbar triggers. Every element inside a toolbar shares an identical `34px` height.
- **`lg` (`38px` height, `8px` radius, `14px` font, `px-4`)** — Exclusively for standalone authentication/install form inputs and full-width primary submit buttons.
- **Status Badges (`22px` height, `6px` radius, `11px` medium font, `px-2`, `6px` circular dot prefix)** — Single uniform badge size everywhere; always `whitespace-nowrap`; zero oversized decorative pills or fake marketing tags ("PRO").

### Button Hierarchy
- **Primary:** Solid Precision Cobalt (`#2F5FD0` Light / `#4F7DF3` Dark), pure white text, flat machined finish, zero outer glow. Maximum ONE primary button per page header or modal footer.
- **Secondary:** Pure Alabaster (`#FFFFFF`) / Graphite (`#14161B`) with `1px` Hairline Silver border, Obsidian Slate text.
- **Danger:** Soft Crimson Rose outline/ghost in table rows (`text-rose-600 hover:bg-rose-50`); solid Crimson Rose (`#BE123C`) ONLY inside destructive confirmation modals or page-level `全部下线`.
- **Ghost:** Borderless subtle hover fill for icon buttons and inline table actions.

### Uniform Card Anatomy & Equal-Height Grid Contract
- **Outer Shell (`ui-card`):** `10px` radius, `1px solid` hairline border (`#E4E6EB` Light / `rgba(255,255,255,0.08)` Dark), whisper shadow (`0 1px 2px rgba(17,19,24,0.04)`).
- **Fixed 3-Zone Card Structure:**
  - **Card Header (`48px` height, `px-5`, bottom `1px` hairline):** Left = `14px` semi-bold title + optional muted inline subtitle; Right = `sm` (`28px`) action or legend.
  - **Card Body (`p-5` for content cards, `p-0` for full-bleed tables):** Uses `flex-1` so sibling cards in a multi-column row always stretch to identical height.
  - **Card Footer (`44px` height, `px-5`, top `1px` hairline, subtle `#FAFAFB` / `rgba(255,255,255,0.02)` tint):** Aligns bottom baselines identically across left and right cards in any grid row.
- **Equal-Height Grid Rule:** Every multi-column row (`grid-cols-12`, `grid-cols-2`, `grid-cols-3`) enforces `items-stretch` with `flex flex-col` cards. Adjacent cards NEVER have ragged bottom edges or mismatched header/footer heights.

### Uniform KPI Strip Anatomy (`104px` Fixed Height)
- One single bordered horizontal card divided cleanly by `1px` vertical hairlines (5 columns on Admin Dashboard, 4 columns on Sessions & Agent Dashboard).
- Every KPI cell shares an IDENTICAL 3-line internal skeleton (`px-5 py-4`):
  1. **Label Row (`20px`):** `12px` Muted Graphite label left + `16px` crisp Lucide line icon right (never mixing arbitrary badges into some cells and not others).
  2. **Value Row (`32px`, `mt-1.5`):** `24px` JetBrains Mono `tabular-nums` semi-bold numeral.
  3. **Meta Row (`18px`, `mt-1`):** Single-line `12px` Steel Ash contextual summary (`truncate`).

### Data Tables, Modals & Slide-Over Drawers
- **Data Tables:** Full-width inside `ui-card` (`p-0`), `40px` tinted header (`#F8F9FA` Light / `#181B22` Dark, `12px` medium Muted Graphite), uniform `46px` rows (`1px` dividers), `whitespace-nowrap` on keys, status badges, durations, and inline `sm` (`28px`) row action buttons; `44px` pagination footer.
- **Modal Width Tiers:** Compact confirm/adjust `420px` · Standard CRUD form `540px` · Complex editor (App settings / JS Cloud Function) `720px`. Fixed `52px` header, scrollable `p-5` body, fixed `56px` footer with right-aligned `md` (`34px`) Cancel + Primary buttons.
- **Slide-Over Detail Drawer (`UiDrawer`):** `480px` fixed width, right-anchored overlay with subtle backdrop (`bg-zinc-950/25`), fixed `56px` header, scrollable `p-5` body, zero compression of the underlying table.

## 5. Layout Principles & Universal Page Skeleton
- **Pure Navigation Sidebar:** `224px` fixed left sidebar on desktop (collapsing to a smooth slide-out drawer below `1024px`) dedicated exclusively to clean branding (`MixrAuth` minimal shield mark at top, `52px` height aligned with topbar), grouped navigation (`应用工作区` vs `平台管理`, uniform `34px` nav items with `8px` radius), and compact operator profile footer (`56px`).
- **Slim Top Header (`52px`) with Vercel-Style Breadcrumb Switcher:** Sticky translucent backdrop (`rgba(255,255,255,0.85)` Light / `rgba(11,12,15,0.85)` Dark with `backdrop-filter: blur(12px)`). Left = inline breadcrumb app switcher `[● 演示应用 demo ⌄] / 当前页面`; Right = concise `md` (`34px`) utility controls (`代理入口`, theme toggle, refresh).
- **Universal 4-Zone Page Skeleton (Identical across all 17 Console Views):**
  - Container: `max-w-[1320px] mx-auto px-6 py-6 space-y-5`.
  - **Zone 1 (Page Header, `min-h-[40px]`):** Left `18px` title + `12px` 1-line subtitle; Right `md` (`34px`) action group (`gap-2`).
  - **Zone 2 (Optional KPI Strip `104px` or Tab Bar `36px`):** Unified hairline-bordered strip or clean underline tabs.
  - **Zone 3 (Optional Filter Toolbar, single `34px` row):** Segmented status tabs (`34px`) left + search input (`w-64`, `34px`) & filter selects (`34px`) right.
  - **Zone 4 (Primary Card / Equal-Height Grid):** Full-width data table card or `items-stretch` equal-height card grid (`gap-4`).
- **Split-Screen Auth & Setup:** Desktop asymmetric 45:55 split screen for Admin Login, Agent Login, and First-Time Install Wizard; collapses cleanly to single column below `768px`.

## 6. Motion & Interaction
- Smooth `150ms cubic-bezier(0.2, 0.8, 0.2, 1)` transitions on hover, focus, tabs, and modal/drawer overlays.
- Perpetual subtle breathing pulse on live online session indicator dots (`#15803D` / `#34D399`).
- Contextual floating bulk-action bar smoothly enters from bottom when table rows are selected.
- Exclusively GPU-composited `transform` and `opacity` animations.

## 7. Anti-Patterns (Strictly Banned)
- No emojis anywhere in UI chrome, navigation, headers, or badges (use crisp Lucide line icons exclusively).
- No `Inter` font and no serif fonts.
- No pure `#000000` black backgrounds or harsh neon purple/cyan gradients or glowing buttons.
- No heavy drop shadows or bubbly consumer `rounded-3xl` cards.
- No 3-column generic marketing card grids inside console pages.
- No fabricated metrics, fake SLA percentages, or placeholder AI jargon ("Elevate", "Next-Gen", "Nexus", "John Doe").
- No overlapping text over visuals; every control occupies its own clean spatial zone.
