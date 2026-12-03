# Tama3DS

[English](README.md) · **中文** · [日本語](README.ja.md)

本項目讓你可以使用Nintendo 3DS將資源透過紅外線傳送到Tamagotchi P’s、iD 和 iD L，或使用New Nintendo 3DS系列主機透過NFC將資源傳送到Tamagotchi 4U和4U+。

![Tama3DS](Tama3DS.gif)

Made by @Yun21305, 2026.

> **非商業使用**：本專案禁止轉售或用於任何形式的商業活動。



## 安裝

**CIA（推薦）**

從 [Releases 頁面](../../releases) 下載 `Tama3DS.cia`，並使用 FBI 安裝。

**3DSX（Homebrew Launcher）**

從 [Releases 頁面](../../releases) 下載 `Tama3DS.3dsx`，放入 `sdmc:/3ds/`，再從Homebrew Launcher啟動。

## 設定SD卡

在SD卡根目錄建立 `tama` 資料夾（`sdmc:/tama/`），並將下載的資源檔案（`.jpg` 或 `.jpeg`）放進去。請使用為你的Tamagotchi機型製作的資源。你可以用子資料夾整理檔案。

**已經在使用Tama3DS？** 你可以沿用現有的資料夾結構。若 `tama/` 中沒有 `Ps/` 或 `4U/` 資料夾，兩種模式都會瀏覽同一個資源庫。

如果想把紅外線和NFC資源分開，可以這樣整理：

```text
SD 卡/
└── tama/
    ├── Ps/              ← 紅外線系列資源
    │   ├── P's/
    │   ├── iD/
    │   └── iD L/
    └── 4U/              ← NFC系列資源
        ├── Toys/
        └── Wallpapers/
```

- 建立 `Ps/` 或 `4U/` **其中任一個**資料夾，就會啟用分開瀏覽。若改用這種結構，請將現有的紅外線資源和資料夾移到 `Ps/`，並將NFC資源放到 `4U/`。
- 這兩個模式資料夾的名稱不分大小寫（例如 `Ps`、`PS`、`ps`，以及 `4U`、`4u`）。裡面的子資料夾可以自行命名，也可以省略。
- 每種模式都會記住上次瀏覽的位置。

請保留資源JPG原檔。用影像編輯器重新儲存可能會移除檔案中的道具資料。

## 使用方式

點選3DS觸控螢幕底部的模式切換按鈕，或進入設定頁面調整型號。紅外線傳輸請選 **P’s**，NFC傳輸請選 **4U**。

### 紅外線（P’s、iD、iD L）

1. 在Tamagotchi上開啟下載選單，停在等候接收的畫面。
2. 將3DS和Tamagotchi的紅外線感應窗對準。
3. 在3DS的 **P’s** 模式中選擇道具，按 **A** 傳送。保持感應窗對準，直到傳輸完成。

### NFC（4U、4U+）

NFC傳輸需要內建NFC的New Nintendo 3DS系列主機。（一定要帶【新】字的才可以）

1. 在Tamagotchi上開啟連線選單，將游標移到 **4U App**。
2. 在3DS的 **4U** 模式中選擇道具，按 **A** 開始傳輸。
3. 在Tamagotchi上確認選擇 **4U App（4Uアプリ）**，然後把Tamagotchi的背面貼上3DS觸控螢幕中央，直到傳輸結束。
4. 如果Tama3DS顯示 **Check toy receipt**，請先確認Tamagotchi是否收到道具，再決定要不要重試。

## 操作按鍵

- **上／下** 選擇檔案或資料夾。
- **左／右** 上一頁或下一頁。
- **A** 開啟資料夾、閱讀 `.txt` 檔案或傳送資源。
- **B** 返回。
- **SELECT** 開啟關於與設定。可切換模式、調整P’s模式的**紅外線速度**或4U模式的 **NFC 標頭讀法**，也可開啟除錯記錄。
- **START** 在傳輸中長按可取消。（在 `.3dsx` 版的檔案瀏覽畫面按START，可返回Homebrew Launcher。）

開啟除錯記錄後，紅外線記錄會寫入 `Ps_irda_debug.txt` 和 `Ps_irda_dump.txt`，NFC 記錄則會寫入 `4U_debug.log`。檔案會存到目前模式的資料夾。若兩種模式共用資料夾，則會存到 `sdmc:/tama/`。

## 從原始碼編譯

需要安裝devkitPro的 `3ds-dev` 套件組（含libctru、citro2d、citro3d），並將 `bannertool` 和 `makerom` 加入 `PATH`。

```sh
make        # 產生 .3dsx
make cia    # 產生 .cia（需要 bannertool 和 makerom）
```

打包CIA時請使用隨附的 `app.rsf`，其中包含紅外線（`ir:u`）與 4U NFC（`i2c::NFC` 和 `gpio:NFC`）所需的服務權限。

## 致謝

- **PspIrDA** 由Mathieu Albinet開發，提供IrDA、IrLAP、IrLMP、TinyTP與OBEX通訊堆疊。其基礎是Gerd Rausch（BlauLogic）的IrDA堆疊，採BSD類型授權，詳見 `COPYRIGHT`。
- **stb_image** 由Sean Barrett開發，用於解碼JPEG縮圖，採公有領域或MIT授權。
- **Doridian/3dsir** 提供 `ir:u` 的傳送行為筆記，記錄了 `WaitSendTransfer` 會取消傳輸的情況。
- **devkitPro** 提供libctru、citro3d、citro2d。
- **3dbrew.org** 提供紅外線技術文件。

## 3DS 移植筆記

### 紅外線

- `iruInit` 需要以 `0x1000` 為邊界對齊的緩衝區，可用 `memalign` 配置。
- 呼叫 `iruSendData(..., true)` 會在約10毫秒後取消傳輸。請等待 `GetSendFinishedEvent`，再輪詢 `GetTransferState`。
- 3DS的紅外線收發都容易遺失訊框的第一個位元組。Tama3DS每次都會額外送出10個BOF，並要求對端額外送出48個BOF，收發切換間隔為10毫秒。
- 在半雙工連線上，接連傳送RR與I-frame會造成碰撞，因此重試時只重送I-frame。移植時也修正了原通訊堆疊混用有號與無號整數的長度檢查。

### 4U NFC

- NFC傳輸使用New Nintendo 3DS系列主機內建的NFC控制器。
- 4U道具是末尾附有 `TAMAGO` 道具資料的JPEG檔。Tama3DS讀取後會將這些資料封裝成NDEF訊息，透過NFC的LLCP和SNEP傳送。
- 傳輸流程包含交握、道具傳送，以及Tamagotchi的收件回覆。若已送出道具，但收件回覆流程未完成，程式會顯示 **請查看玩具收件結果**。

## 授權

PspIrDA／BlauLogic的程式碼保留原有授權，詳見 `COPYRIGHT`。

## 哪裡可以下載資源

- 在TamaPlanet選擇你的Tamagotchi機型，即可瀏覽iD、iD L、P’s或4U的下載內容。[TamaPlanet下載區](https://tamaplanet.com/component/content/category/downloads)
- Fuzzy N Chic整理了P’s的相關資源。[Fuzzy N Chic的Tamagotchi P’s資源](https://www.fuzzy-n-chic.com/tamaps.html)

  感謝TamaPlanet和Fuzzy N Chic的團隊蒐集、整理這些資源，並與Tamagotchi社群分享！


---

## 支持開發

如果Tama3DS幫助你獲得了一些便利，讓你與TAMA玩得更開心，歡迎請我吃一顆糖或喝杯咖啡。  ☕ 萬分感謝！💝
（目前僅支持微信讚賞碼QQ，其它路徑還在趕工。）

<details>
<summary>查看讚賞碼</summary>
<br>
<img src="wechat-qr.jpg" width="240" alt="WeChat讚賞碼">
</details>

---

## HOME 選單 3D 橫幅徵求協助

目前 3D 橫幅會在 HOME 選單上持續旋轉。若你知道如何修正，歡迎提交Pull Request。

**開發期間的測試結果（測試超過 8 天）**

**當機（HOME 選單發生 `FAR 00000008` 資料中止）**

- **空的 `world` 節點**會讓HOME選單立即當機。HOME選單會讀取 `world` 底下的網格，缺少網格子節點時就會存取空指標。
- **同時帶有動畫及子節點的節點**也會造成當機。帶有動畫的節點必須是葉節點。

**旋轉（使用pycgfx）**

- 缺少 `world` 節點時，HOME選單會讓整個場景繞Y軸旋轉。
- 在根骨骼上設定 `BillboardMode = YAxial (5)` 後，場景仍會旋轉。

**使用 NW4C（NintendoWare for CTR）的測試結果**

- **模型重疊在中心**。在中間群組骨骼上套用 `BillboardMode = YAxial` 會覆蓋其變換，將子節點拉回原點，導致六個部件全部疊在一起。只在根骨骼套用此設定即可解決重疊。
- **模型太大或太小**。每根骨骼內部的縮放值乘以1500，再搭配匯出選項 `Magnify = 20`，需要手動校準偏移群組的縮放。
- **場景仍會旋轉**。即使調整好billboard設定和縮放，HOME選單在部分配置下仍會旋轉場景。
- **動畫沒有播放**。透過二進位檢查確認輸出有有效的骨骼動畫資料，但實機未播放。NW4C和pycgfx輸出的動畫內部格式有所不同，HOME選單忽略動畫的確切原因仍待確認。

**參考資料**

- 紋理對齊與取樣器修正。[Themezer-3DS 的 convert_banner.py](https://github.com/ThemezerNX/Themezer-3DS)
- 透過 `mesh_node_name` 綁定網格和節點。[ClouDS Music FA 的 convert_banner_cgfx.py](https://github.com/Epic0522/ClouDS-Music-FA)
