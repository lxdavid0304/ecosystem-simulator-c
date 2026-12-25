# Final Project A 實作計畫：2D 生態系統模擬器（生產者 vs. 消費者）

> **專案路徑**：`C:\Users\super\.gemini\antigravity\scratch\final-project-a`  
> **目標語言與環境**：C11（跨平台支援：Windows MinGW-w64 GCC 15.2 + PDCurses 靜態連結；Linux / WSL / macOS + ncurses）  
> **對應講義**：《程式設計 Final Project A》（Slides 1–6、15–17）

---

## 1. 專案目標與架構總覽

本專案以 **MVC / 引擎與介面分離（Headless Core + Curses UI）** 架構實作 `24 × 80` 格的 2D 生態模擬系統：

```text
final-project-a/
├── plan.md                 # 本實作與驗收計畫
├── CMakeLists.txt          # 跨平台建置設定（支援 MinGW+PDCurses 與 Linux+ncurses）
├── Makefile                # 備用輕量建置腳本（mingw32-make / make）
├── third_party/
│   └── pdcurses/           # Windows 端 PDCurses (wincon) 原始碼或靜態庫（零外部 DLL 依賴）
├── src/
│   ├── main.c              # 程式進入點、CLI 參數解析、防呆輸入流程、主迴圈調度
│   ├── sim.h               # 模擬核心資料結構與公開 API（完全不依賴 curses）
│   ├── sim.c               # 生態模擬核心引擎（O(P+C) 更新、O(1) 隨機配置與刪除）
│   ├── input.h             # 啟動參數與標準輸入防呆解析介面
│   ├── input.c             # 安全字串讀取與數值邊界驗證（fgets + strtoll）
│   ├── ui.h                # 終端機渲染與鍵盤控制介面
│   └── ui.c                # ncurses / pdcurses 畫面繪製、彩色主題、HUD 與互動熱鍵
└── tests/
    └── test_sim.c          # 核心引擎與防呆邏輯單元測試（標準 <assert.h>，零外部依賴）
```

### 為什麼要把 `sim.c` 與 `ui.c` 分開？
1. **可測試性**：`sim.c` 不依賴終端機畫面，可用固定亂數種子（`seed`）進行毫秒級自動化單元測試，徹底消滅「第 3 回合 vs 第 4 回合」等肉眼難以察覺的邏輯錯誤。
2. **可維護性**：未來要調整符號、配色、視窗排版或加分遊戲功能，完全不會動到核心演算法。

---

## 2. 需求規格與精確狀態機（對應講義 Slides 2–6）

### 2.1 世界地圖與方向定義
- **地圖大小**：固定 `ROWS = 24`，`COLS = 80`，總格數 `MAX_CELLS = 1920`。
- **8 鄰居方向索引 `0~7`**（對應 Slide 2 圖示）：

| 方向 | 0 (左上) | 1 (上) | 2 (右上) | 3 (右) | 4 (右下) | 5 (下) | 6 (左下) | 7 (左) |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `(dr, dc)` | `(-1,-1)` | `(-1, 0)` | `(-1,+1)` | `(0,+1)` | `(+1,+1)` | `(+1, 0)` | `(+1,-1)` | `(0,-1)` |

- **地圖邊界規則**：採用**硬邊界（Hard Wall，不捲繞）**。超出 `[0, 23] × [0, 79]` 的方向視為不可進入／不可繁殖位置。

### 2.2 生產者（Producer）規則與時間軸
- **屬性**：`r, c`（座標）、`breed_timer`（繁殖計時器，初值 `0`）、`age`（存活回合數，初值 `0`）、`last_tick`（避免同回合重複行動）。
- **每回合（Tick）行為**：
  1. `age++`（飽和上限 `UINT16_MAX`）；若 `breed_timer < 4`，則 `breed_timer++`（**飽和遞增，上限鎖定在 `4`，嚴防 `uint8_t` 長時間受困後於第 256 回合溢位歸 0**）。
  2. 掃描 `0~7` 中「在界內且為空格」的鄰居，存入固定陣列 `empty_dirs[8]`，計數為 `k`。
  3. **若 `breed_timer >= 4`（經過 3 單位時間，第 4 個單位時間）**：
     - 若 `k == 0`（四周皆滿或靠牆無空位）：**無法繁殖，也無法移動**（`breed_timer` 保持飽和值 `4`，待未來一有空位即可繁殖）。
     - 若 `k >= 1`：隨機選擇一個空鄰居 `(nr, nc)`，**母體移動至 `(nr, nc)`**，並在**原位置 `(r, c)` 產生一隻新生產者**（`breed_timer = 0, age = 0, last_tick = current_tick`，本回合不再行動）；母體 `breed_timer` 歸 `0`。
  4. **若 `breed_timer < 4`**：
     - 若 `k >= 1`：隨機移動至一個空鄰居 `(nr, nc)`。
     - 若 `k == 0`：停在原地。
- **時間軸驗證**：Tick 0 生成 (`timer=0`) → Tick 1 (`1`, 移動) → Tick 2 (`2`, 移動) → Tick 3 (`3`, 移動) → **Tick 4 (`4`, 一變二，歸 0)** → Tick 8 再次繁殖。

### 2.3 消費者（Consumer）規則與時間軸
- **屬性**：`r, c`（座標）、`starve_timer`（未進食計時器，初值 `0`）、`age`（存活回合數，初值 `0`）、`eaten_count`（累計進食數）、`last_tick`。
- **移動與覓食策略**：
  - 預設採用 **生態覓食優先（Hunt Mode）**：掃描 `0~7` 鄰居，分別收集 `prod_dirs[8]`（有生產者的格子）與 `empty_dirs[8]`（空格）。若周圍有生產者，優先隨機挑一隻移動過去吃掉；否則隨機挑一空格移動。（另保留編譯期／啟動旗標 `--random-walk` 可切換為純隨機漫步模式，供報告比較兩種生態平衡差異。）
- **每回合（Tick）行為**：
  1. `age++`（飽和上限 `UINT16_MAX`）。
  2. 掃描 `0~7` 鄰居（在界內）。
  3. **若決定移動至生產者位置 `(nr, nc)`（吃到生產者）**：
     - 立即移除 `(nr, nc)` 上的生產者（`O(1)`）。
     - 消費者自 `(r, c)` 移至 `(nr, nc)`，`starve_timer = 0`，`eaten_count++`（飽和上限 `UINT16_MAX`）。
     - **複製成兩隻**：呼叫 `try_spawn_consumer_adjacent(sim, nr, nc, exclude_r, exclude_c)` 搜尋 `(nr, nc)` 周圍 `0~7` 的空位隨機生成子代（`starve_timer = 0, age = 0, last_tick = current_tick`）。若無符合條件之空位，則**複製失敗**（記錄統計 `failed_clones++`，不崩潰）。
       > *設計備註（複製空間規則）*：若允許子代落於剛離開的 `(r, c)`，正常移動後 `(r, c)` 恆為空，實戰中不會觸發複製失敗；若開啟嚴格模式（預設旗標 `strict_clone_space = true`，即檢查 `(nr, nc)` 其餘 7 格是否尚有空位，不含剛騰出的 `(r, c)`，或提供 `--relaxed-clone` 切換），則講義「0~7 無空間可放，複製失敗」於實戰與整合測試皆真實可達。預設採 `strict_clone_space = true` 以完整體現講義所有規則分支。
  4. **若本回合未吃到任何生產者**：
     - `starve_timer++`。
     - **若 `starve_timer >= 4`（經過 3 單位時間，第 4 個單位時間仍未吃到任何生產者）**：**死亡**，自地圖與陣列移除（`O(1)`）。
     - **若 `starve_timer < 4`**：若 `empty_dirs` 非空，隨機移至一空格；否則停在原地。
- **時間軸驗證**：Tick 0 生成 (`starve=0`) → Tick 1 未吃 (`1`) → Tick 2 未吃 (`2`) → Tick 3 未吃 (`3`，進入瀕死警告狀態) → **Tick 4 若仍未吃到 (`4`) 立即死亡**；若 Tick 4 吃到則 `starve=0` 存活並複製。

### 2.4 回合更新順序（對應 Slide 5 Hint）
1. **精確 Tick 遞增約定**：`sim_init()`／`sim_reset()` 結束時 `sim->tick = 0`（所有初始生物 `last_tick = 0`）；每次呼叫 `sim_step()` **函式開頭即執行 `sim->tick++`**（首次模擬為 Tick 1），隨後所有新生成（分裂、複製）或回合間熱鍵新增（`p`/`c`/`b`）的生物均設 `last_tick = sim->tick`，確保本回合新生者不會二次行動、回合間新增者於下一回合準時行動。
2. 每回合固定順序：**`sim->tick++` → 更新所有生產者 → 更新所有消費者 → 寫入本回合 Ring Buffer 歷史紀錄 → 所有生物完成動作後統一重繪畫面**。
3. **統一採用單向正向 Swap-Remove 迴圈**（不採用奇偶反向遍歷，避免尾端移除時索引越界風險；且 Swap-Remove 本身會自然打散實體排列順序，加上初始隨機置放已能避免方向偏差）。

### 2.5 進階加分項目（對應 Slide 6「你也可以」）
- **多狀態視覺符號與顏色**（支援彩色與無色終端機自動降級；**Windows 下停用 `A_BLINK`** 改用 `A_BOLD` 亮色，避免 Console 將閃爍渲染成刺眼底色）：
  - 一般生產者：`*`（綠色）
  - 即將分裂的成熟生產者（`breed_timer == 3`）：`+`（亮綠粗體）
  - **快死的生產者（周圍 8 格出現消費者，面臨被吃風險）**：`!`（亮黃粗體，直接對應 Slide 6「快死的生產者有不同符號」）
  - 受困生產者（周圍 8 格全滿無法動彈且無消費者）：`.`（暗白／灰）
  - 一般消費者：`C`（青色）
  - 快餓死的消費者（`starve_timer == 3`）：`c`（亮紅粗體）
  - 活得很久的資深消費者（`age >= 12` 或 `eaten_count >= 3`）：`@`（金黃粗體）
- **遊戲化 HUD、即時趨勢視覺化與上帝模式操作介面**：
  - **頂部／底部 HUD 狀態列**：回合數 `Tick`、生產者數、消費者數、障礙牆數、累計出生／吃掉／餓死／複製失敗數、目前覓食模式（`HUNT` / `RAND`）、模擬速度（ms/tick）、運行狀態（RUN / PAUSE / EXTINCT）與即時事件提示列。
  - **即時生態比例條（Live Population Ratio Bar）**：以固定寬度彩色條即時呈現「生產者（綠）／消費者（青）／障礙牆（灰）／空地」佔比（整數比例防除零與越界）。
  - **ASCII 族群趨勢小圖（Live Sparkline / Trend Chart）**：以固定長度 Ring Buffer（`HISTORY_LEN = 60`）記錄最近 60 回合的生產者與消費者數量，於 HUD 下方繪製純 ASCII 雙軌高度波形（使用標準 ASCII 字元 `_ . - = + ^ #`，確保 Windows Console 零亂碼），直觀展現經典掠食者—獵物震盪曲線（Lotka-Volterra）。
  - **即時鍵盤控制與上帝模式（非阻塞，20ms 短切片 `napms(20)` + 排空 `getch()`）**：
    - `p` / `P`：中途隨機加入 1 隻／10 隻生產者
    - `c` / `C`：中途隨機加入 1 隻／10 隻消費者
    - `m` / `M`：**即時切換消費者行為模式**——「狩獵模式（`HUNT`，優先吃相鄰生產者）」vs「純隨機漫步（`RAND`）」，Demo 可現場對比兩種策略對生態平衡的影響
    - `w` / `W`：**上帝模式地形**——`w` 自空位池隨機取起點並隨機選水平或垂直方向延伸投放至多 12 格石頭障礙牆（`#`，遇地圖邊界或任何非空格立即停止延伸，絕不覆蓋生物／越界）；`W`（Shift+`w`）一鍵清除所有障礙牆並歸還空位池
    - `b`：**上帝模式「天降甘霖」**——於空位隨機補充最多 50 隻生產者（`last_tick = sim->tick`，拯救瀕危生態）
    - `x`：**上帝模式「生態瘟疫」**——精確定義 `kill_count = consumer_count / 2`（當 `consumer_count <= 1` 時淘汰 `0` 隻以保留最後火種並於 HUD 提示）；透過連續 `kill_count` 次 `idx = rng_range(sim->consumer_count); remove_consumer_at(sim, idx);` 執行無偏隨機抽樣（等效部分 Fisher-Yates，嚴格 $O(C)$）
    - `Space`：暫停／繼續
    - `n` / `N`：暫停時單步前進 1 回合（方便 Demo 講解規則！）
    - `+` / `-`：加速／減速（範圍 `50ms ~ 2000ms`）
    - `r` / `R`：清除牆壁與趨勢紀錄，並依 `Sim` 內保存的原始 `init_producers` / `init_consumers` 重新隨機開始
    - `q` / `Q`：安全離開並顯示本次模擬結算摘要

---

## 3. 時間複雜度與空間複雜度設計

本設計**完全避免模擬過程中的動態記憶體配置（zero `malloc`/`free`）**，並消滅滿格隨機重試造成的效能退化（Coupon Collector 問題）。

### 3.1 核心資料結構
```c
#define GRID_ROWS   24
#define GRID_COLS   80
#define MAX_CELLS   (GRID_ROWS * GRID_COLS) // 1920
#define HISTORY_LEN 60                      // 趨勢圖 Ring Buffer 長度

typedef enum {
    CELL_EMPTY    = 0,
    CELL_PRODUCER = 1,
    CELL_CONSUMER = 2,
    CELL_WALL     = 3   // 上帝模式石頭障礙牆（不可穿越、不可繁殖）
} CellType;

typedef struct {
    uint8_t  type;   // CELL_EMPTY / CELL_PRODUCER / CELL_CONSUMER / CELL_WALL
    int16_t  index;  // 指向 producers[] 或 consumers[] 的索引，空格與牆壁為 -1
} GridCell;          // 4 bytes

typedef struct {
    uint8_t  r, c;
    uint8_t  timer;       // 生產者為 breed_timer；消費者為 starve_timer
    uint16_t age;
    uint16_t eaten_count; // 僅消費者使用
    uint64_t last_tick;
} Entity;                 // 16 bytes

typedef struct {
    uint16_t producers;
    uint16_t consumers;
} HistoryPoint;           // 4 bytes (60 筆共 240 bytes)
```
搭配 **雙向索引空位集合（Dense Empty-Cell Pool）** 與 **內嵌可重現 PRNG（`xorshift64*`）**：
- `uint16_t empty_cells[MAX_CELLS]`：緊密儲存所有空位的一維編號 `id = r * 80 + c`。
- `int16_t  pos_in_empty[MAX_CELLS]`：記錄每個格子 `id` 在 `empty_cells[]` 中的位置（非空則為 `-1`）。
- `int empty_count`：目前空位總數；`int wall_count`：目前障礙牆格數（不變量：`producer_count + consumer_count + wall_count + empty_count == MAX_CELLS`）。
- `HistoryPoint history[HISTORY_LEN]` + `int history_head, history_count`：固定長度環狀緩衝區（Ring Buffer），每回合 $O(1)$ 記錄族群數量供 ASCII 趨勢小圖繪製。
- `bool random_walk_mode`：即時行為開關（`false` = 狩獵模式、`true` = 純隨機漫步模式）。
- `uint64_t rng_state`：內嵌於 `Sim` 結構中的獨立 64-bit PRNG（`xorshift64*`，搭配 `splitmix64` 初始化種子；若初始化結果為 `0` 則強制回退為非零常數 `0x9E3779B97F4A7C15ULL`，杜絕 `xorshift64*` 全零鎖死），解決 Windows MinGW `RAND_MAX == 32767` 與跨平台 `rand()` 不可重現問題，並讓多個測試彼此完全隔離。
- `int init_producers, init_consumers`：保存原始啟動數量，供熱鍵 `R` 精確重置。

### 3.2 複雜度分析表（令 $N = R \times C = 1920$，$P =$ 生產者數，$C =$ 消費者數）

| 操作 | 時間複雜度 | 實作關鍵 | 備註 |
| :--- | :---: | :--- | :--- |
| 系統初始化與清空 | $O(N)$ | 線性填滿 `empty_cells[0..N-1]` | 僅啟動執行一次 |
| 初始隨機置放 $P+C$ 隻 | **$O(P + C)$** | 自 `empty_cells[0..empty_count-1]` 隨機抽樣＋Swap-Remove | 即使 $P+C=1920$ 也絕不重試、不卡死 |
| 中途熱鍵新增 1 隻生物 | **$O(1)$** | 自 `empty_cells` 隨機取索引並 Swap-Remove | 99.9% 滿格依然嚴格 $O(1)$ |
| 單隻生物移動／檢查鄰居 | **$O(1)$** | 固定檢查至多 8 個方向，直接更新 `grid` 與 `empty_cells` | 最多 8 次陣列存取 |
| 生物死亡／被吃移除 | **$O(1)$** | 實體陣列 Swap-Remove＋同步更新被交換實體的 `grid[r][c].index` | 零元素搬移 |
| 單回合完整模擬更新 | **$O(P + C)$** | 僅遍歷存活的 `producers[]` 與 `consumers[]`，不掃空地 | 最壞 $O(N)$，稀疏時極快 |
| 記錄族群歷史與繪製趨勢小圖 | **$O(1)$** | Ring Buffer 單點寫入 $O(1)$；繪製固定 60 欄純 ASCII 趨勢與比例條 $O(60) = O(1)$ | 無動態配置 |
| 上帝模式事件（`w`/`W`/`b`/`x`/`m`） | $O(1)$ ~ $O(N)$ | 切換模式 `m`、放短牆 `w`（$\le 12$ 格）、天降甘霖 `b`（$\le 50$ 隻）皆為 $O(1)$；瘟疫 `x` 為 $O(C)$；清牆 `W` 為 $O(N)$ | 僅於按鍵觸發 |
| 終端機畫面重繪 | $O(N)$ 緩衝 / $O(\Delta)$ I/O | `curses` 虛擬緩衝差異比對，僅輸出變動格 | 螢幕無閃爍 |
| **總空間複雜度** | **$O(N)$（固定約 77 KB）** | `grid` (7,680 B) + `producers` (30,720 B) + `consumers` (30,720 B) + `empty_pool` (7,680 B) + `history` (240 B) = 77,040 B (~75.2 KiB) | 靜態常數空間、無記憶體洩漏風險 |

### 3.3 Swap-Remove 遍歷不變量（防止跳格或重複更新）
在消費者更新迴圈中，個體可能「死亡（移除）」或「複製（附加至陣列尾端）」：
```c
int i = 0;
while (i < sim->consumer_count) {
    if (sim->consumers[i].last_tick == sim->tick) {
        i++; // 本回合已處理或剛出生，直接跳過
        continue;
    }
    sim->consumers[i].last_tick = sim->tick;
    bool died = step_one_consumer(sim, i);
    if (!died) {
        i++; // 存活，前進至下一格
    }
    // 若 died == true：remove_consumer_at(sim, i) 已將尾端元素換入位置 i，
    // 不遞增 i，下一輪立即檢查換入的元素（若為新生則被 last_tick 跳過，若未處理則正常執行）。
}
```
- **終止性證明**：每次迴圈要嘛 `consumer_count` 減 1，要嘛 `i` 加 1，因此總迭代次數嚴格 $\le 2C$，時間複雜度嚴格 $O(C)$，且保證每隻舊消費者**精確執行一次**、每隻新消費者**本回合零次**。

---

## 4. 邊界限制與防呆清單（Edge Cases & Foolproofing）

### 4.1 輸入防呆（啟動輸入 & CLI 參數）
| 情境 | 防呆處理方式 |
| :--- | :--- |
| 輸入非數字（如 `abc`、`12a`、`3.14`、純空白） | 使用 `fgets()` 讀取整行並以 `strtoll()` 檢查 `endptr`，拒絕並重新提示，絕不用裸 `scanf("%d")` 造成無窮迴圈。 |
| 輸入超長字串（如 1000 字元） | 偵測行末無 `\n` 時安全清空該行剩餘緩衝區，避免殘留字元污染下一次輸入。 |
| 負數或整數溢位（如 `-5`、`99999999999999999999`） | 檢查 `errno == ERANGE`、`val < 0`、`val > MAX_CELLS`。 |
| 總數超過地圖上限（`P + C > 1920`） | 使用防溢位比較 `C > MAX_CELLS - P`，清楚顯示剩餘可輸入上限並要求重輸。 |
| 特殊邊界值 `P=0, C=0` | 允許啟動（或顯示提示「目前為空沙盒，可按 P/C 加入生物」），不可除以 0 或崩潰。 |
| 特殊邊界值 `P=1920, C=0` / `P=0, C=1920` / `P+C=1920` | 依 `empty_cells` $O(P+C)$ 完整鋪滿 1920 格，不卡死；所有生產者無空位不移動不分裂，所有消費者 4 回合後全數餓死（或吃掉生產者）。 |
| 使用者按 `Ctrl+D` / `Ctrl+Z`（EOF） | 偵測 `fgets() == NULL`，友善印出訊息並以退出碼 `0` 正常結束。 |
| CLI 選項錯誤（如 `--seed abc`、`--seed -1`、`--speed -10`） | 解析 `--seed` 前顯式拒絕前導負號（避免 `strtoull` 靜默回繞）；無效選項立即顯示用法說明並安全退出。 |

### 4.2 執行期邊界與終端機防呆
| 情境 | 防呆處理方式 |
| :--- | :--- |
| 座標越界（角落 `(0,0)`、`(23,79)` 與四邊） | 所有鄰居存取統一經 `in_bounds(r, c)` 過濾，絕不對負索引或 `>=24 / >=80` 取值。 |
| 地圖已滿（`empty_count == 0`）時狂按 `p`/`c`/`P`/`C`/`w`/`b` 熱鍵 | 立即檢查 `empty_count == 0` 並於 HUD 顯示「地圖已滿」，直接返回 `false`，不進入迴圈；批量新增（`+10` / 甘霖 `+50` / 短牆 `<=12` 遇界或非空即停）依剩餘空位安全截斷；`consumer_count <= 1` 時按 `x` 瘟疫淘汰 `0` 隻並提示。 |
| 比例條與 ASCII 趨勢圖數值邊界 | 比例條整數寬度強制夾限 `p_w + c_w + w_w <= bar_width` 並確保 `empty_w >= 0`；Ring Buffer 讀取採正數取餘 `(history_head - history_count + k + HISTORY_LEN) % HISTORY_LEN`；繪圖顯式防護 `history_count == 0` 與 `max_val == 0`（絕不除以 0）。 |
| 終端機視窗太小（`< 24 × 80`）與縮放 | 收到 `KEY_RESIZE` 時，於 PDCurses 端顯式呼叫 `resize_term(0, 0)` 同步 `LINES`/`COLS`；小於 `24 × 80` 暫停繪製並提示放大；`24~28` 列切為無框精簡模式；`29~33` 列顯示外框＋HUD＋單行比例條；`>= 34 × 84` 完整展開外框＋HUD＋比例條＋ASCII 雙軌趨勢小圖。 |
| 異常中斷（`Ctrl+C` / `SIGINT` / 關閉視窗） | 維護 `static bool ui_active = false`，僅在 `initscr()` 成功後設為 `true`、`endwin()` 後設為 `false`，確保 `atexit(ui_cleanup)` 絕不重複或提前呼叫 `endwin()`；同時於 Windows 註冊 `SetConsoleCtrlHandler`（攔截 `CTRL_C_EVENT` / `CTRL_CLOSE_EVENT`）並以原子退出旗標讓主迴圈安全結束。 |
| 長時間執行計數溢位 | `tick` 與累計統計欄位全數使用 `uint64_t`。 |
| 速度調整越界 | 速度間隔強制夾限（clamp）於 `[50, 2000]` 毫秒。 |
| 雙重狀態不一致防禦（Debug Invariant） | 實作 `sim_check_invariants(const Sim *sim)`：驗證 `producer_count + consumer_count + wall_count + empty_count == 1920`、每筆 `grid` 與實體陣列雙向索引一致、`CELL_WALL` 的 `index == -1`、`pos_in_empty` 一致、`history_count <= HISTORY_LEN`，於單元測試中每回合呼叫！ |

---

## 5. 建置策略（依本機實測環境）

已確認本機工具鏈為 **Windows + WinLibs MinGW-w64 GCC 15.2.0 + CMake + mingw32-make**（另有 WSL）：
- **本機未預裝 `pdcurses` 標頭與靜態庫**：實作階段將直接把 **PDCurses (wincon backend)** 原始碼內嵌於 `third_party/pdcurses/` 並由 `CMakeLists.txt` 編譯成靜態庫 `libpdcurses.a` 連結（確保**離線可重現建置**），產出單一獨立執行檔 `eco_sim.exe`（免額外搬 DLL，Demo 錄影與交作業最穩定）。
- **跨平台標頭封裝與 `bool` 衝突防護**（`ui.c`）：
  ```c
  #include <stdbool.h>  // 必須先於 <curses.h>，避免 PDCurses 自行定義衝突的 bool
  #ifdef _WIN32
  #include <curses.h>   // PDCurses
  #else
  #include <ncurses.h>  // Linux / WSL / macOS
  #endif
  ```
- **編譯警告嚴格化（隔離第三方庫）**：僅針對我們自己的 `src/` 與 `tests/` target 啟用 `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Werror`；`third_party/pdcurses` 靜態庫 target 獨立編譯並明確指定 `-std=gnu99`（因本機 GCC 15.2 預設 C23 將 `bool` 視為保留字），不套用 `-Werror` 避免第三方編譯阻斷。

---

## 6. 測試與驗證策略（回答：這題需要寫 Test 嗎？）

**結論：需要寫精簡的核心單元測試（`tests/test_sim.c`），但不需要對 `ncurses`/`pdcurses` 畫面寫自動化 UI 測試。**

### 6.1 自動化單元測試清單（`tests/test_sim.c`，使用 `<assert.h>`）
1. **初始化與不變量測試**：
   - `P=0, C=0`、`P=1920, C=0`、`P=0, C=1920`、`P=1000, C=920` 均能正確置放且通過 `sim_check_invariants()`。
   - `P + C > 1920` 或負數參數呼叫初始化 API 回傳錯誤碼。
2. **角落、四邊界與方向索引驗證測試**：
   - 驗證方向陣列 `0~7` 嚴格對應 Slide 2 座標偏移 `(-1,-1)` 至 `(0,-1)`。
   - 置於 `(0,0)`、`(0,79)`、`(23,0)`、`(23,79)` 的生物移動 100 回合絕不越界。
3. **生產者繁殖精確時機與防溢位測試**：
   - 單一生產者於空地：Tick 1~3 數量必為 1；**Tick 4 數量必變為 2**，且新舊兩隻於 Tick 4 皆不會二次行動。
   - 生產者被 8 隻生物包圍連續 **300 回合（> 256）**：全程不移動也不繁殖，且 `breed_timer` 飽和維持於 `4` 不溢位；第 301 回合移除 1 隻鄰居後立即成功繁殖。
4. **消費者捕食、複製、餓死與 Swap-Remove 交互測試**：
   - 單一消費者於空地（無食物）：Tick 1~3 存活（Tick 3 `starve_timer == 3`）；**Tick 4 精確死亡**（數量變 0）。
   - 消費者於第 3 或第 4 回合鄰近出現生產者：成功吃掉生產者、`starve_timer` 歸 0 存活、並複製成 2 隻消費者。
   - **整合級複製無空間測試**：在 `strict_clone_space = true` 下將生產者周圍其餘 7 格填滿，令消費者進食該生產者，驗證「吃掉成功但複製失敗（`failed_clones == 1`）」且不覆蓋既有生物、不損壞不變量。
   - **同回合新生＋死亡 Swap-Remove 交互測試**：多隻消費者同回合內同時發生「前端繁殖（尾端新增）＋中段死亡（尾端換入）」事件，驗證新舊消費者執行次數嚴格正確（舊的恰 1 次、新的 0 次）。
   - **先生產者再消費者交互測試**：驗證同回合內生產者移動後，消費者以更新後的地圖位置進行捕食判定。
5. **中途增生、滿格防呆與可重現性測試**：
   - 滿格 `1920` 時呼叫 `sim_spawn_random()` 回傳 `false` 且不破壞不變量。
   - 驗證相同 `--seed` 執行兩次產生完全一致的最終地圖與統計（同時涵蓋預設 Hunt Mode 與 `--random-walk` 模式）。
6. **輸入解析防呆測試（`input.c`）**：
   - 測試 `"abc"`、`""`、`"-1"`、`"1921"`、`"12abc"`、`"999999999999999999999"`、負數 `--seed -5` 均回傳解析失敗；`"0"`、`"1920"`、`" 42 \n"`、`"+5"`、`"-0"`、超長行（>256 字元殘留截斷）與 `EOF` 均安全處理無崩潰。
7. **上帝模式、重置與趨勢 Ring Buffer 測試**：
   - 障礙牆（`CELL_WALL`）：驗證生物無法移入或繁殖到牆格；放牆 `w`（含遇邊界／非空即停與滿格截斷）與清牆 `W` 後 `empty_count` 與不變量完全還原。
   - 天降甘霖 `b` 與瘟疫 `x`：驗證空場、滿場、`C == 0`、`C == 1`（淘汰 `0` 隻）與 `C == 11`（精確淘汰 `5` 隻）等邊界情況皆不崩潰且通過 `sim_check_invariants()`。
   - 行為模式即時切換（`m`）：驗證切換 `random_walk_mode` 後下回合行為即時生效且可重現。
   - 歷史趨勢 Ring Buffer：連續執行 150 回合（`> HISTORY_LEN = 60`），驗證正數取餘讀取順序、`history_count == 60` 與最新資料正確性。
   - **`sim_reset()`（`r`/`R`）整合測試**：在投放障礙牆 `w`、觸發 `b`/`x` 與推進多回合後呼叫 `sim_reset()`，驗證 `wall_count == 0`、`tick == 0`、`history_count` 重置、人數精確還原為 `init_producers`/`init_consumers`，且通過 `sim_check_invariants()`。
   - **PRNG 零種子防護測試**：傳入 `seed = 0` 驗證 `rng_state != 0` 且能正常產生非零隨機序列。
8. **壓力與長跑不變量測試**：
   - 多組隨機種子（含高密度 `900+900` 與隨機穿插上帝模式事件）連續模擬 1000 回合，每回合驗證 `sim_check_invariants()` 全部通過。

### 6.2 人工與 Demo 驗證清單（UI 層）
- 編譯無任何警告（`-Wall -Wextra -Wpedantic`）。
- 實際執行 `eco_sim.exe` 測試錯誤輸入攔截、正常啟動、彩色符號顯示（一般／成熟／瀕危／受困／快餓死／資深）、即時生態比例條與 ASCII 雙軌趨勢圖。
- 測試完整互動與上帝模式熱鍵：`p`/`P`/`c`/`C`、`m`（狩獵↔隨機切換）、`w`/`W`（放牆／清牆）、`b`（甘霖）、`x`（瘟疫）、`Space`/`n`/`+`/`-`/`r`/`q`。
- 縮放終端機視窗測試 `< 80×24`、`24~33` 列精簡模式與 `>= 34×84` 完整趨勢圖模式的自動切換。
- 確認按 `Ctrl+C` 或 `q` 離開後 PowerShell 終端機顯示正常無亂碼。

---

## 7. 開發里程碑（實作順序）
1. **M1 — 建置環境與 PDCurses 整合**：建立目錄、`CMakeLists.txt` / `Makefile`，編譯通過最小 curses hello-world 驗證。
2. **M2 — 核心引擎與輸入防呆（`sim.c` + `input.c`）**：完成所有資料結構、$O(P+C)$ 更新、上帝模式邏輯、趨勢 Ring Buffer 與 `sim_check_invariants()`。
3. **M3 — 單元測試全通過（`tests/test_sim.c`）**：跑通上述 8 大類自動化測試。
4. **M4 — Curses 遊戲化介面（`ui.c` + `main.c`）**：完成彩色地圖、HUD、即時生態比例條、ASCII 雙軌趨勢圖、上帝模式熱鍵與視窗縮放防呆。
5. **M5 — 整合驗收與 Demo 確認**：確認可流暢錄影並整理報告素材（架構圖、複雜度分析、測試結果與 AI 對話紀錄）。
