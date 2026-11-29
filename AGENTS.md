## Project Constraints

- 默认用户界面语言是中文；新增本地 Web UI 文案时先写中文，再提供英文切换。
- 语言切换入口必须放在设备设置里，不要单独做登录页、首页提示或弹窗。
- TFT 当前只内置 ASCII 点阵字体；没有引入中文点阵/字库前，屏幕上的语言状态使用 `ZH` / `EN` 这类 ASCII 标记。
- Setup AP 的 SSID 必须使用 `fuckingBms_` 加随机后缀；首启或旧配置不符合当前策略时要自动重生并保存。
- Setup AP 密码必须是 8 位随机数字，并且二维码页面必须把当前 SSID 和当前密码同时显示出来。
- 新增或更新 UI preview 图片必须放在仓库根目录的 `preview/` 目录里。

## 发布要求

- 每次产出新的 Android、ESP 固件或 Web 正式版本，完成验证后都要上传到 GitHub `wintsa123/espBmsSetting` 的 `updates` 分支和 Cloudflare `fuckbms.com`。涉及 APK 与固件协议联动时，两者作为同一批次发布。
- APK 递增 `versionCode` 并更新 `versionName`，沿用正式签名。固件按实际验证过的板型发布，保留其他板型条目。Web 静态资产有变更时按现有流程签名更新清单并保留历史版本。
- 使用 `scripts/publish-update-server.py` 生成 APK、固件与更新清单。Cloudflare 通过 `espBmsSetting` 的 `wrangler.jsonc` 部署 `fuckbms` Worker，部署目录须保留线上其他静态资源和历史下载。
- 上传后分别读取两端公开更新清单，核对版本、目标板型和下载地址，并比对下载产物的大小及 SHA-256。发布总结须注明各渠道验证结果。单纯本地构建、刷机或暂存产物不算发布。
- 缺少发布权限、签名材料或一端上传失败时，保留待发布产物并明确报告尚未完成的渠道和阻塞原因。

<!-- gitnexus:start -->
# GitNexus — Code Intelligence

This project is indexed by GitNexus as **esp32BMSGPS** (6758 symbols, 14128 relationships, 591 execution flows).

> Index stale? Run `node .gitnexus/run.cjs analyze --index-only` from the project root — it auto-selects an available runner. No `.gitnexus/run.cjs` yet? Bootstrap with `npx`, `bunx`, or `pnpm dlx` — e.g. `bunx gitnexus@latest analyze` (npm 11 npx crash; #1939).

## Always Do

- **MUST run impact analysis before editing indexable code symbols.** Use `impact({target: "symbolName", direction: "upstream"})` (MCP) or `node .gitnexus/run.cjs impact "symbolName" --direction upstream --repo .` (CLI fallback); report callers, processes, and risk. Pure explanatory text has no symbol-impact requirement. For runtime configuration, generated templates, and agent instructions, inspect their actual consumers and generated outputs; analyze affected code symbols when applicable. Never substitute grep for available graph analysis.
- **MUST analyze graph changes before committing.** Use `detect_changes({scope: "all"})` (MCP) or `node .gitnexus/run.cjs detect-changes --scope all --repo .` (CLI fallback). `partial: true` or `truncated: true` is not a clean check — a zero means unseen, not unaffected; re-run it. For regression review: `detect_changes({scope: "compare", base_ref: "main"})` or `node .gitnexus/run.cjs detect-changes --scope compare --base-ref "main" --repo .`.
- **MUST warn the user** if impact analysis returns HIGH or CRITICAL risk before proceeding with edits. This warning is not an extra approval gate. Impact analysis supplies evidence, not authorization; retain any explicit approval required for the operation.
- **MUST treat `risk: UNKNOWN` as unresolved, not as low.** An empty caller set is not evidence the symbol is unused — it can also mean the callers are not resolvable by the index (plain-object property access, dynamic dispatch, cross-language calls). `impact` pairs `UNKNOWN` with a `riskNote` saying so. Confirm with a text search before treating the symbol as safe to change or delete; do not proceed on the strength of a zero.
- When exploring unfamiliar code, use `query({search_query: "concept"})` to find execution flows instead of grepping. It returns process-grouped results ranked by relevance. Ordinary graph queries do not invoke a full planning pipeline or its process questions.
- When you need full context on a specific symbol — callers, callees, which execution flows it participates in — use `context({name: "symbolName"})`.
- For security review, `explain({target: "fileOrSymbol"})` lists taint findings (source→sink flows; needs `analyze --pdg`).

## Never Do

- NEVER edit a function, class, or method before MCP/CLI impact analysis.
- NEVER ignore HIGH or CRITICAL risk warnings from impact analysis, and never read `UNKNOWN` as an all-clear — it means the walk could not answer, which is the one verdict that requires confirming by other means.
- NEVER rename symbols with find-and-replace — use `rename` which understands the call graph.
- NEVER commit before MCP/CLI graph change analysis.

## Resources

| Resource | Use for |
| --- | --- |
| `gitnexus://repo/esp32BMSGPS/context` | Codebase overview, check index freshness |
| `gitnexus://repo/esp32BMSGPS/clusters` | All functional areas |
| `gitnexus://repo/esp32BMSGPS/processes` | All execution flows |
| `gitnexus://repo/esp32BMSGPS/process/{name}` | Step-by-step execution trace |

## CLI

| Task | Read this skill file |
| --- | --- |
| Understand architecture / "How does X work?" | `.claude/skills/gitnexus-exploring/SKILL.md` |
| Blast radius / "What breaks if I change X?" | `.claude/skills/gitnexus-impact-analysis/SKILL.md` |
| Trace bugs / "Why is X failing?" | `.claude/skills/gitnexus-debugging/SKILL.md` |
| Rename / extract / split / refactor | `.claude/skills/gitnexus-refactoring/SKILL.md` |
| Tools, resources, schema reference | `.claude/skills/gitnexus-guide/SKILL.md` |
| Index, status, clean, wiki CLI commands | `.claude/skills/gitnexus-cli/SKILL.md` |

<!-- gitnexus:end -->
