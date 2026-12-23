# 2D 生態系統模擬器（Producers vs. Consumers）

以 **C11** 與 **PDCurses / ncurses** 實作的 `24 × 80`（1,920 格）即時 2D 生態系統模擬器（Final Project A）。採用 **Headless Core + Curses UI（MVC 分離）** 架構，結合雙向索引空位池與 Swap-Remove 緊密實體陣列，實現零動態記憶體配置（zero `malloc`/`free`）、嚴格 $O(P+C)$ 回合更新，並內建即時生態比例條、60 回合 ASCII 雙軌族群趨勢圖與互動上帝模式。

---

## 功能特色

- **精確生態規則引擎（Headless Core）**：
  - **生產者（Producer）**：每回合隨機移動至 8 鄰居空格；經過 3 單位時間、於第 4 回合分裂為兩隻（母體移至相鄰空位、子代生成於原位）。四周無空位時停止移動與繁殖，計時器飽和鎖定於 `4` 防止 `uint8_t` 溢位。
  - **消費者（Consumer）**：預設採 **狩獵模式（Hunt Mode）**（相鄰 8 格有生產者時優先捕食），亦可透過 `--random-walk` 或執行期按 `m` 即時切換為 **純隨機漫步（Random Walk）**。吃到生產者後重置飢餓計時並嘗試於周圍空位複製（支援預設嚴格空間判定與 `--relaxed-clone`）；連續 4 回合未進食則餓死。
  - **完全可重現性**：內嵌獨立 64-bit `xorshift64*` PRNG（搭配 `splitmix64` 與零種子保護），在 Windows 與 Linux 相同 `--seed` 下結果完全一致。
- **多狀態彩色符號與響應式儀表板**：
  - 依視窗大小自動切換 4 種版面（`< 80×24` 縮放提示、`24~28` 列精簡無框、`29~33` 列標準外框＋比例條、`>= 84×34` 完整雙軌 ASCII 趨勢儀表板）。
  - Windows 端停用 `A_BLINK` 改以 `A_BOLD` 高亮，避免終端機刺眼底色；支援 `KEY_RESIZE` 與 `Ctrl+C` 安全復原終端機。
- **互動上帝模式（God Mode）**：執行中可即時加減生物、切換狩獵／隨機策略、投放／清除石頭障礙牆、觸發天降甘霖（+50 生產者）與生態瘟疫（-50% 消費者）、暫停、單步前進與動態調速。
- **高嚴謹防呆與自動化單元測試**：`fgets` + `strtoll`/`strtoull` 防呆輸入、8 大類核心與壓力不變量單元測試（`<assert.h>`，零外部依賴）。

---

## 視覺符號說明

| 角色 | 符號 | 狀態說明 | 顏色樣式 |
| :--- | :---: | :--- | :--- |
| 生產者 | `*` | 一般生產者 | 綠色 |
| 生產者 | `+` | 成熟（`breed_timer == 3`，下回合將分裂） | 亮綠粗體 |
| 生產者 | `!` | 瀕危（周圍 8 格有消費者，面臨被吃風險） | 亮黃粗體 |
| 生產者 | `.` | 受困（周圍無空位且無消費者） | 暗白／灰 |
| 消費者 | `C` | 一般消費者 | 青色 |
| 消費者 | `c` | 瀕死警告（`starve_timer == 3`，下回合未進食將餓死） | 亮紅粗體 |
| 消費者 | `@` | 資深存活者（`age >= 12` 或 `eaten_count >= 3`） | 金黃粗體 |
| 地形 | `#` | 上帝模式石頭障礙牆（不可穿越、不可繁殖） | 亮白粗體 |

---

## 專案目錄結構

```text
ecosystem-simulator-c/
├── README.md               # 本專案說明文件
├── plan.md                 # 詳細架構、狀態機與驗收計畫
├── report.md               # 課程期末報告與開發除錯紀錄
├── CMakeLists.txt          # 跨平台 CMake 建置設定
├── Makefile                # 跨平台 Make 備用建置腳本
├── third_party/
│   └── pdcurses/           # 內嵌 PDCurses (wincon) 原始碼（Windows 靜態連結，零 DLL 依賴）
├── src/
│   ├── sim.h / sim.c       # 模擬核心引擎（O(P+C) 更新、O(1) 空位池、Ring Buffer、不變量檢查）
│   ├── input.h / input.c   # CLI 與標準輸入防呆解析（fgets + strtoll/strtoull）
│   ├── ui.h / ui.c         # PDCurses / ncurses 渲染、比例條、ASCII 趨勢圖與縮放防呆
│   └── main.c              # 程式進入點、訊號處理、20ms 非阻塞主迴圈與結算摘要
└── tests/
    └── test_sim.c          # 8 大類核心引擎、邊界防呆與 1000 回合壓力單元測試
```

---

## 快速開始（建置與執行）

### 1. 取得原始碼

```bash
git clone https://github.com/lxdavid0304/ecosystem-simulator-c.git
cd ecosystem-simulator-c
```

### 2. 編譯專案

#### Windows（MinGW-w64 GCC + CMake，推薦）
Windows 端已內嵌 PDCurses 原始碼，**不需要預先安裝任何外部函式庫**，產出的 `eco_sim.exe` 亦無額外 DLL 依賴：

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

或使用 `mingw32-make`：

```powershell
mingw32-make all
```

#### Linux / WSL / macOS（需預裝 `libncurses-dev`）

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
# 或使用 Makefile：
make all
```

### 3. 執行模擬器

建議將終端機視窗調整至 **`84 × 34` 以上** 以完整顯示生態比例條與雙軌 ASCII 趨勢圖：

```powershell
# 互動輸入初始生產者與消費者數量（Windows CMake 建置）
.\build\eco_sim.exe

# 直接以 CLI 參數啟動（方便重現實驗與錄影 Demo）
.\build\eco_sim.exe -p 250 -c 40 --seed 2026 --speed 150
```

---

## CLI 參數與互動熱鍵

### CLI 啟動參數

| 參數 | 說明 | 預設值 |
| :--- | :--- | :--- |
| `-p`, `--producers <N>` | 初始生產者數量（`0..1920`） | 互動輸入 |
| `-c`, `--consumers <N>` | 初始消費者數量（`0..1920 - P`） | 互動輸入 |
| `--seed <U64>` | 固定亂數種子（非負 64 位元整數） | 時間戳記 |
| `--speed <MS>` | 每回合時間間隔（`50..2000` 毫秒） | `250` |
| `--random-walk` | 啟用消費者純隨機漫步模式（取代預設狩獵模式） | 關閉（Hunt Mode） |
| `--relaxed-clone` | 允許消費者複製於剛離開的原格（取代預設嚴格模式） | 關閉（Strict） |
| `-h`, `--help` | 顯示參數說明 | — |

### 執行期互動熱鍵

| 按鍵 | 功能 |
| :---: | :--- |
| `Space` | 暫停／繼續模擬 |
| `n` / `N` | 單步前進 1 回合（便於規則展示與除錯） |
| `+` / `-` | 加速／減速（`50ms ~ 2000ms`） |
| `p` / `P` | 隨機加入 `1` 隻／`10` 隻生產者 |
| `c` / `C` | 隨機加入 `1` 隻／`10` 隻消費者 |
| `m` / `M` | 即時切換消費者行為模式（`HUNT` ↔ `RAND`） |
| `w` / `W` | 隨機投放一段石頭障礙牆（至多 12 格）／清除所有障礙牆 |
| `b` / `B` | 上帝模式「天降甘霖」：隨機補充最多 50 隻生產者 |
| `x` / `X` | 上帝模式「生態瘟疫」：無偏隨機淘汰 50% 消費者（若 `<= 1` 隻則保留火種） |
| `r` / `R` | 重置地圖（清除牆壁與歷史紀錄，依初始數量重新隨機開始） |
| `q` / `Q` | 安全退出並於終端機列印模擬結算摘要 |

---

## 演算法與複雜度摘要

令地圖格數 $N = 24 \times 80 = 1920$、生產者數量為 $P$、消費者數量為 $C$：

| 操作 | 時間複雜度 | 實作方式 |
| :--- | :---: | :--- |
| 初始隨機配置 $P+C$ 隻 | $O(P + C)$ | 雙向索引空位池抽樣＋Swap-Remove，滿格絕不重試卡死 |
| 中途新增單隻生物 | $O(1)$ | 空位池直接隨機抽取並 Swap-Remove |
| 生物死亡／被吃移除 | $O(1)$ | 實體陣列 Swap-Remove 同步更新 `grid[r][c].index` |
| 單回合完整模擬更新 | $O(P + C)$ | 僅遍歷存活實體陣列，不掃描空地 |
| 記錄歷史與繪製趨勢圖 | $O(1)$ | 固定長度 60 回合 Ring Buffer |
| **總空間複雜度** | **$O(N)$（約 75 KiB）** | 固定靜態結構，模擬全程零 `malloc`/`free` |

---

## 執行自動化單元測試

```powershell
# 透過 CTest（CMake）
ctest --test-dir build --output-on-failure

# 或透過 Makefile
mingw32-make test
```

測試涵蓋 8 大類驗證：初始化與滿格不變量、8 方向與四角邊界、生產者第 4 回合繁殖與 300 回合受困防溢位、消費者捕食／複製／餓死與同回合 Swap-Remove 交互、滿格防呆與跨模式可重現性、輸入防呆與超長行截斷、上帝模式／重置／Ring Buffer，以及 3 組種子 × 1,000 回合高密度壓力不變量驗證。

---

## 相關文件與授權

- 實作規劃書：[plan.md](plan.md)
- 期末報告與除錯紀錄：[report.md](report.md)
- 內嵌第三方函式庫：`third_party/pdcurses`（[PDCurses](https://pdcurses.org/)，Public Domain）
