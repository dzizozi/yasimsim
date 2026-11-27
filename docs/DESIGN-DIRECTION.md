# YaSimsim — DESIGN-DIRECTION (locked 25/11/2026)

Chosen by the owner: **Glassy Sidebar V10** (reference video by Arastoo on Instagram, already rebuilt for Sika),
with its **original colours** (dark blue glass + white panel). Option 1 of the 25/11 question.

## References
- Glassy Sidebar V10 motion rebuild: `design/ref_glassy_sidebar.html` (from the Sika project).
- Sika settings built on it: `design/ref_sika_expanded_ar.png`.
- Rejected boards kept for history: `design/board.html` (Native / Vault / Glass).

## Layout (same UI on Windows and macOS — one Tauri 2 front end)
- Window background: deep blue radial gradient `#2f5199 → #0b1630 → #04070f`.
- **Sidebar on the trailing side** (right in Arabic, left in French/English).
  - Collapsed rail 76 px, capsule of dark-blue glass: YaSimsim mark on top, round section icons, the device card at the bottom.
  - Expanded 232 px with a spring (~0.45 s, slight overshoot); labels fade in after 0.12 s.
  - Hover: icon scales 1.32 and morphs circle → rounded square (r 14/42); neighbours 1.12.
  - Selected item = **white tab flowing seamlessly into the light content panel**, straight extension of the panel whose junction corners are ROUNDED (radius 18, drawn with radial-gradient inside the sidebar only; never box-shadow spill that shows as horns — owner rejected horns and sharp corners 25/11), slides with a spring (~0.38 s).
- Sections: الحالة · الأجهزة المرتبطة (badge = count) · Apple Watch · ربط جهاز جديد · الأمان والسجل · عام.
- Content panel `#f4f6fb`, white rows radius 12, rows fade/rise with a small stagger.
- Bottom card: this device (name + OS + Tailscale/LAN address).

## Tokens
- Glass: `linear-gradient(180deg, rgba(125,155,235,.42), rgba(18,28,58,.6))` + blur 22 px + inner 1 px white 28 %.
- Brand gradient `#6C3BEF → #3B82F6 → #19C9EB`: ONLY on switches, primary buttons and the logo tile.
- Text on panel `#14234a`, secondary `#55607a`; on glass `#eaf0ff`, secondary `#a9b8de`.
- Status: ready `#22a06b`, locked `#f5a524`, error `#e5484d`. Badges amber `#f5a524` on `#1b1300`.
- Fonts: IBM Plex Sans Arabic (Arabic), Inter (Latin), JetBrains Mono (addresses, IDs). All OFL.
- Icons: Phosphor (MIT) SVG, never emoji.

## Rules
- Languages: Arabic, French, English; RTL mirroring; numbers/IDs isolated with `<bdi>`.
- Respect Reduce Motion (cross-fade only).
- Touch ID / Windows Hello prompts are the system dialogs, never imitated.
- OUT: emoji icons, light-theme sidebar, gradients on large surfaces, imitation of Apple/Microsoft logos.
