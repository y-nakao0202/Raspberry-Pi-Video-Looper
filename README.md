# LIVE STAND SYSTEM

展示台用の動画ループ再生システムです。Raspberry Pi Zero W と 440×1920 の縦長ディスプレイで、電源を入れると、番号を付けた動画（`01_xxx.mp4` など）を番号順に繰り返し再生します。

[TOLDOTECHNIK/Raspberry-Pi-Video-Looper](https://github.com/TOLDOTECHNIK/Raspberry-Pi-Video-Looper) をもとに作っています。

## 特長

- Buildroot 2021.11 で作る軽量 Linux（Linux 5.10）
- 起動画面（進捗バー付き）から、そのまま全画面ループ再生（omxplayer）
- 複数の動画を番号順に再生。再生できない動画は飛ばす
- LED リング（WS2812B）と LED テープを、再生中の動画の色か指定した色で光らせる
- PC に USB でつなぐと USB メモリとして見え、動画を差し替えられる
- 再生と LED の設定は、設定画面でも変えられる。Windows ではアプリ（`LSS-Settings.exe`）、Mac などではブラウザ（`settings.html`）で開く。LED の光り方をその場でプレビューできる
- `LSS-Settings.exe` で設定している間は、LSS の画面と LED にも同じ映像と設定を映して確かめられる（USB でつないだまま）
- ネットワーク機能なし
- 再生中は SD カードに何も書き込まない（電源を抜いて終わらせても安全）

## 起動時の動作

起動するたびに USB の接続先を調べ、次のどちらかのモードで動きます。PC の検出は最大1秒待ちます。

| 接続先 | モード | 動作 |
| --- | --- | --- |
| PC | USB ストレージモード | 動画領域（`LSS_VIDEO`）を PC から USB メモリとして読み書きできる。再生はせず、LED も点けない |
| USB 電源 | 再生モード | 動画領域を読み取り専用でマウントし、動画を番号順に繰り返し再生する |

### 起動ロゴと進捗バー

LSS ロゴは、Linux の起動中に画面が使えるようになった時点で、カーネルが表示します。そのあと起動画面（psplash）が同じ位置にロゴを描き直し、進捗バーを加えます。

| バー | タイミング |
| --- | --- |
| 10% | 起動画面の表示開始 |
| 80% | 動画領域のマウント完了 |
| 100% | 再生する動画を確認し、再生の準備が整った |

100% になった直後に再生を始めます。最初のフレームが出るまでは 100% の起動画面がそのまま残り、黒い画面は挟みません。動画が動き出したら（omxplayer に DBus で再生位置を問い合わせて判断）、すぐに LED を点け、起動画面を閉じます。DBus で答えが得られないときは、5秒待ってから閉じます。

### 起動を速くするための設定

| 設定 | ファイル | 内容 |
| --- | --- | --- |
| `initial_turbo=60` | `config.txt` | 起動直後から CPU を最高速度（1000MHz）で動かす。カーネルの速度制御が始まるまで、最大60秒 |
| `cpufreq.default_governor=ondemand` | `cmdline.txt` | 起動後は負荷に応じて CPU の速度を上げ下げする。指定しないと最低速度（700MHz）のままになる |
| `BR2_LINUX_KERNEL_LZ4=y` | `configs/rpi0w_tt_defconfig` | カーネルを展開の速い LZ4 で圧縮する |
| `boot_delay=0` と `disable_splash=1` | `config.txt` | ファームウェアの待ち時間と、虹色の画面を省く |
| `dtoverlay=disable-wifi` と `dtoverlay=disable-bt` | `config.txt` | 使わない Wi-Fi と Bluetooth を止め、起動時にそのドライバを読み込まないようにする。使う場合は、この2行を外したうえで、必要なソフトとファームウェアをイメージに加える |

`config.txt` と `cmdline.txt` は `board/tt_rpi/post-image.sh` が作ります。

### 画面に出るメッセージ

| メッセージ | 意味 |
| --- | --- |
| `USB STORAGE MODE` | PC に接続中（正常） |
| `STARTING VIDEO` | 再生を開始中（正常） |
| `VIDEO NOT FOUND` | 動画領域の `Videos` フォルダに、番号の付いた動画（`01_xxx.mp4` など）がない |
| `VIDEO FAILED` | どの動画も再生できなかった（動画の形式が合わないなど） |
| `VIDEO MOUNT FAILED` / `ERROR VIDEO PARTITION` | 動画領域を読めない |

## 動画の入れ替え

1. Pi Zero の USB データ用ポートと PC を USB ケーブルでつなぐ
2. PC に `LSS_VIDEO` ドライブが出たら、`Videos` フォルダに動画をコピーする（不要な動画は削除する）
3. ドライブを安全に取り外し、PC からケーブルを抜く
4. 通常の USB 電源につなぐと、動画が番号順に再生される

### 動画領域（`LSS_VIDEO`）の中身

```
LSS_VIDEO
├── LSS-Settings.exe     設定画面（Windows）
├── Readme.txt           利用者向けの説明
├── Config
│   ├── Config.txt       再生と LED の設定（lss-player が読む）
│   └── settings.html    設定画面（ブラウザ。LSS-Settings.exe もこれを表示する）
└── Videos               再生する動画（01_xxx.mp4 など）
```

- 再生するのは `Videos` フォルダの動画だけです。ドライブの直下に置いた動画は再生しません。
- FAT なので、フォルダやファイルの名前の大文字・小文字は区別しません（`videos`、`config.txt` でも読みます）。
- この中身は `board/tt_rpi/post-image.sh` が作ります（genimage の vfat はフォルダを作れないため、mtools で作っています）。

### 動画の名前と再生順

- 名前は半角数字で始め、拡張子を `.mp4`（大文字の `.MP4` も可）にします。例: `01_opening.mp4`、`02_商品紹介.mp4`、`10_ending.mp4`
- 先頭の数字の小さい順に再生し、最後まで行ったら最初に戻ります。数字は飛んでいてもかまいません（`01` の次が `05` など）。
- 先頭の数字が同じ動画は、名前の順に再生します。`1` と `01` は同じ数字として扱います。
- 数字で始まらないファイル（`video.mp4` など）と、`.mp4` 以外のファイルは再生しません。
- 動画が1本だけなら、その動画を切れ目なくループ再生します。
- 動画が2本以上あるときも、黒い画面を挟まずに次の動画に切り替わります。再生中に次の動画を裏で開いて最初のフレームで止めておき、今の動画が終わったらすぐに再生します（下の「動画の切り替え」）。
- 再生を始められない動画（壊れている、形式が合わないなど）は飛ばし、次の起動までは再生しません。
- 音声は再生しません。ディスプレイにスピーカーがないため、音声の処理そのものを止めています（omxplayer の `--aidx=-1`）。

動画の形式と解像度は、最初に入れた動画に合わせてください。同じ説明が動画領域の `Readme.txt` にも入っています。

### 動画の切り替え

omxplayer は1回の起動で1本の動画しか再生できず、起動には Pi Zero で1〜2秒かかります。そのため、次の動画を前もって起動しておきます。

1. 動画 A が映ったら、次の動画 B の omxplayer を A の下のレイヤーで起動します。B は低い優先度（nice 10）で起動し、A の再生を邪魔しないようにします。
2. B は一時停止したまま起動し、最初のフレームを表示して待ちます。A が画面全体を覆っているので、B は見えません。
3. A が終わって消えると、すぐ下の B の最初のフレームが見えます。そこで B を再生し、優先度を元に戻して、次の動画 C を同じように準備します。

- 一時停止したまま最初のフレームを表示する `--start-paused` は、omxplayer へのパッチ（`board/tt_rpi/patches/omxplayer/`）で加えたオプションです。omxplayer は再生を始めるとき、時計を最初のフレームの0.2秒前から動かします。そのため、ふつうに一時停止すると時計が最初のフレームの手前で止まり、何も表示しません。このままだと、A が消えてから B が動き出すまで黒い画面が見えてしまいます。`--start-paused` では、時計を最初のフレームから始めます。
- omxplayer への一時停止・再生の指示は、`lss-player` が最初に起動する専用の DBus で送ります（`dbus-send`）。最初の動画が動き出したかどうかも、この DBus で再生位置を問い合わせて確かめます。
- `fit=letterbox` では、B が A の黒い帯の部分から見えてしまうため、B を透明にして待たせ、切り替えるときに表示します。このため、切り替えで一瞬だけ黒くなることがあります。
- 動画が1本だけのときは、これまでどおり omxplayer の中でループ再生します（次の動画の準備はしません）。
- 準備に3回続けて失敗したら（DBus が使えない、GPU のメモリが足りないなど）、準備をやめて、前と同じく1本ずつ起動します。そのときは切り替えで一瞬黒くなります。準備できなかった動画も、そのあと普通に起動して再生します。
- 準備の失敗は `/run/lss-player.log` に残ります（`could not get ready ahead: …`、`getting the next video ready does not work here: off` など）。

### 設定画面（`LSS-Settings.exe` / `Config/settings.html`）

動画領域（`LSS_VIDEO`）に入っている設定画面で、下の `Config.txt` の項目を設定できます。ネットワークは使いません。

- 設定画面では、LED リングを **HALO**、LED テープを **ABYSS** と表示します（`Config.txt` の項目名は `light_ring_*` / `light_tape_*` のままです）。
- LED の数（`light_ring_leds` / `light_tape_leds`）は設定画面に出しません。変えるときは `Config.txt` を直接編集します。設定画面で保存しても、`Config.txt` の LED の数はそのまま残ります。

- **Windows:** `LSS-Settings.exe` をダブルクリックします。ブラウザらしさのない専用のウィンドウで開き、同じドライブの `Config/Config.txt` を自動で読み込みます。設定して「保存」（Ctrl+S）し、Pi を USB 電源につなぎ直すと反映されます。
  - ウィンドウには枠もアドレスバーもなく、タイトルバー（ドラッグで移動、ダブルクリックで最大化）と最小化・最大化・閉じるボタンを、設定画面の中に描いています。縁をドラッグすると大きさを変えられます。アイコンも LSS のものです。
  - 画面全体がウィンドウにちょうど収まり、スクロールしません。ウィンドウの大きさに合わせて、全体を拡大・縮小して表示します（1280×900 を基準に、CSS の `zoom`）。GPIO の番号は表示しません。
  - 保存していない変更があるまま閉じようとすると、保存するかどうかを聞きます。
  - 「動画で試す」で、`Videos` フォルダの動画を再生順の一覧から選べます。
  - **LSS に表示:** LSS を USB でつないでいると、プレビューと同じ映像と設定を LSS の画面と LED にも映します（下の「LSS に表示」）。
  - 中身は `settings.html` をそのまま表示するアプリです（[`tools/lss-settings`](tools/lss-settings)、C#、.NET Framework 4.8 と WebView2。どちらも Windows 10 / 11 に入っています）。WebView2 のライブラリは exe の中に入れてあり、ファイルは1つです。動かすときに `%LOCALAPPDATA%\LSS\Settings` を作業用に使い、ドライブに書き込むのは、保存するときの `Config.txt` だけです。
  - WebView2 ランタイムがない PC では、ブラウザで `settings.html` を開きます。
  - 署名のないアプリなので、PC の設定によっては Windows に止められることがあります（Smart App Control など）。そのときは `settings.html` をブラウザで使ってください。
- **Mac など:** `Config` フォルダの `settings.html` をダブルクリックすると、ブラウザで開きます。「Config.txt を開く」で同じフォルダの `Config.txt` を選び、設定して「保存」します。そのあと Pi を USB 電源につなぎ直すと反映されます。
- **保存のしかた:** Chrome と Edge では、`Config.txt` にそのまま上書き保存します（File System Access API）。Safari や Firefox では、ダウンロードした `Config.txt` を `LSS_VIDEO` の `Config` フォルダに上書きコピーします（右上の「⋯」からもダウンロードできます）。
- **書き換えるのは設定の行だけ:** コメントや空行、知らない行はそのまま残します。ファイルにない項目は、末尾に足します。書き方が正しくない行は「読めなかった行」として知らせ、保存すると正しい書き方に直します。
- **読み方は `lss-player` と同じ:** 大文字・小文字や空白を区別せず、正しくない行は無視して初期値にします。
- **プレビュー:** 中央に、縦長ディスプレイ、HALO（リング）、ABYSS（テープ）が光るようすを表示します。`lss-light` と同じ計算をしているので、色の取り方（範囲・ガンマ補正）、明るさ、色味、虹色、電流の上限による減光が、そのまま反映されます。
  - 「動画で試す」で `Videos` フォルダの動画を選ぶと、合わせ方と回転もその動画で確かめられます（ブラウザで再生できる形式のみ）。
  - 画面上の色を取る範囲（HALO / ABYSS の帯）は、ドラッグして動かせます。
- 文字コードは UTF-8 で保存します（Shift_JIS のファイルも読めます）。改行コード（CRLF / LF）は元のファイルに合わせます。

#### LSS に表示（`LSS-Settings.exe`）

LSS を USB で PC につないでいる間（`USB STORAGE MODE`）、`LSS-Settings.exe` で選んでいる映像と設定を、LSS の画面と HALO・ABYSS にも映します。保存しなくても、変えたそばから LSS に出ます。

- プレビューの上の「LSS に表示中」が緑に光っている間は、LSS に映しています。押すと止め、もう一度押すと再開します（この選択は次に開いたときも残ります）。LSS が見つからない間は「LSS 未接続」です。
- 「デモ映像」のときは LSS でもデモ映像（70 秒でひと回り）を、「動画で試す」で選んだときは LSS の `Videos` フォルダのその動画を、くり返し再生します。デモ映像には、合わせ方と回転は効きません（プレビューと同じ）。
- 明るさや色などは LED にすぐ反映します。合わせ方と回転を変えると、動画を最初から再生し直します。
- `LSS-Settings.exe` を閉じると、LSS は `USB STORAGE MODE` の画面に戻り、LED は消えます。
- `Config.txt` は書き換えません。LSS に残すには「保存」し、Pi を USB 電源につなぎ直します。
- しくみ: USB でつないでいる間、LSS は USB メモリと USB シリアルポートを兼ねます（USB ガジェット `g_acm_ms`。Windows 10 / 11 は標準のドライバーで COM ポートとして認識します）。`LSS-Settings.exe` はこのポートを探し、設定と映像の選択を1行ずつ送ります。LSS 側では `lss-player --live` が受け取り、omxplayer と `lss-light`（設定を止めずに受け取る `-u`）を動かします。動画を再生するときだけ `LSS_VIDEO` を読み取り専用でマウントし（毎回マウントし直して、PC からコピーしたばかりの動画も見えるようにします）、LSS からは何も書き込みません。
- USB シリアルを使えない場合は、これまでどおり USB メモリとしてだけ動きます（`g_mass_storage`）。

### 再生設定（`Config/Config.txt`）

動画領域の `Config` フォルダの `Config.txt` で、再生のしかたを変えられます。書き方は `項目=値` です。PC で書き換えて保存し、USB 電源につなぎ直すと反映されます。上の設定画面でも変えられます。

| 項目 | 値 | 内容 |
| --- | --- | --- |
| `fit` | `stretch`（初期値） | 画面いっぱいに引き伸ばす。縦横比が画面と違うと絵が伸び縮みする |
| | `fill` | 縦横比を保って画面いっぱいに表示する。はみ出した部分は切れる |
| | `letterbox` | 縦横比を保って動画全体を表示する。余った部分は黒 |
| `rotate` | `0`（初期値） / `90` / `180` / `270` | 動画を時計回りに回転する。`0` のときは、スマートフォンで撮った動画などに記録された回転情報に従う |
| `order` | `number`（初期値） | ファイル名の先頭の数字の順 |
| | `random` | ランダム。最後まで再生するたびに順番を変え、同じ動画を続けては再生しない |
| `light_ring_color` | `video`（初期値） | LED リングを動画にリンクした色で光らせる。色は `light_ring_area` の範囲から取る（[LED リングとテープ](#led-リングとテープ)） |
| | `rainbow` | LED リングを虹色に光らせ、くるくる回す（動画には関係しない） |
| | `off` | LED リングを消灯する |
| | `#RRGGBB` | LED リングを指定した色で光らせる（例 `#FF8000`） |
| `light_ring_brightness` | `1`〜`100`（初期値 `100`） | LED リングの明るさ（%） |
| `light_ring_area` | `上-下`、`0`〜`100`（初期値 `0-50`） | `video` のときに色を取る画面の範囲。画面の上から何%〜何%か。初期値は上半分 |
| `light_ring_balance` | `赤,緑,青`、各 `0`〜`100`（初期値 `100,100,100`） | LED リングの色味。赤・緑・青それぞれの強さ（%）。テープと色味をそろえるときに使う |
| `light_ring_leds` | `0`〜`300`（初期値 `40`） | LED リングの LED の数。`0` はリングなし |
| `light_tape_color` | `video`（初期値） / `rainbow` / `off` / `#RRGGBB` | LED テープの光らせ方。リングと同じ |
| `light_tape_brightness` | `1`〜`100`（初期値 `100`） | LED テープの明るさ（%） |
| `light_tape_area` | `上-下`、`0`〜`100`（初期値 `50-100`） | `video` のときに色を取る画面の範囲。初期値は下半分 |
| `light_tape_balance` | `赤,緑,青`、各 `0`〜`100`（初期値 `100,100,100`） | LED テープの色味。リングと同じ |
| `light_tape_leds` | `0`〜`300`（初期値 `56`） | LED テープの LED の数。`0` はテープなし |
| `light_tape_order` | `grb`（初期値） / `rgb` / `brg` / `bgr` / `gbr` / `rbg` | LED テープの色の並び。赤が緑や青で出るときに変える |
| `light_limit` | `100`〜`2400`（初期値 `1000`） | LED 全体（リングとテープの合計）に流す電流の上限（mA）。超えそうになると自動で暗くする |

- `#` から行末まではコメントです。大文字・小文字、空白、Windows の改行コード、UTF-8 の BOM は区別しません。
- 書き方が正しくない行は無視し、その項目は初期値で再生します。`Config.txt` がなければ、すべて初期値で再生します。
- 各項目の説明を書いた `Config.txt` が、最初から `Config` フォルダに入っています（元のファイルは `board/tt_rpi/video-config.txt`）。
- 読み込んだ設定と無視した行は、シリアルコンソールの `/run/lss-player.log` で確認できます。

## LED リングとテープ

設定画面では、リングを **HALO**、テープを **ABYSS** と表示します。

再生中は、LED リング（WS2812B、40個）と LED テープ（WS2812B 互換、5V、350mm で56個）を光らせます。リングとテープは、それぞれ別に光らせ方と明るさを決められます。

### 光らせ方

| `light_ring_color` / `light_tape_color` | 光り方 |
| --- | --- |
| `video`（初期値） | 動画にリンク。画面の一部の平均の色で光る。初期値では、リングは画面の上半分、テープは下半分の色 |
| `rainbow` | 動画に関係なく、虹色に光りながらくるくる回る。リングは1周に、テープは端から端までに虹の全色が並び、5秒で1周する |
| `off` | 消灯 |
| `#RRGGBB` | 指定した色で光る（例 `#FFFFFF` 白、`#FF8000` オレンジ） |

- 明るさは `light_ring_brightness` / `light_tape_brightness`（1〜100%）で、リングとテープ別に決めます。
- `video` で色を取る範囲は `light_ring_area` / `light_tape_area` で、画面の上から何%〜何%かを決めます（例 `0-33` は上の3分の1、`80-100` は一番下の2割、`0-100` は画面全体）。ディスプレイを上下逆さまに置いたときは、リングとテープの範囲を入れ替えてください。
- 色味は `light_ring_balance` / `light_tape_balance` で、赤・緑・青それぞれの強さ（0〜100%）を下げて調整します。リングとテープは LED の個体差で色味が少し違うので、そろえたいときに使います。動画にリンクしているときも、指定色のときも効きます。
  - 合わせ方: 両方を `#FFFFFF`（白）にして見比べ、強すぎる色を下げます（例: テープが青っぽければ `light_tape_balance=100,100,85`）。合わせたら `video` に戻します。
  - 100% より上には上げられません。ある色が足りないときは、その色以外の2色を下げます。
- 色コードは、画面に出したときと同じ色に見えるように、動画と同じガンマ補正をかけて LED に出します。そのため、`#808080` のような暗い色コードは、LED ではかなり暗くなります。暗くしたいときは、色コードではなく明るさで調整してください。
- `#` はコメントの印ですが、`light_ring_color=` と `light_tape_color=` の直後の `#` だけは色コードとして読みます。`#` を付けずに `FF8000` と書いてもかまいません。

### つなぎ方と検出線

リングとテープは、どちらか一方だけでも、両方つながなくてもかまいません。どのつなぎ方でも、同じイメージで動画は普通に再生します。設定を変える必要もありません。

リングとテープには、それぞれ**検出線**を1本ずつ足します（下の「配線」）。LSS 側では検出線を入力（プルアップ）にしておき、LED 側では検出線を GND につなぎます。

- LED のプラグが刺さっていれば検出線は GND につながって LOW、抜けていればプルアップで HIGH になります。LSS はこれで、リング（GPIO23）とテープ（GPIO19）がつながっているかを見分けます。
- WS2812B 自体は、つながっているかどうかを返さないので、このための線です。
- `lss-player` が再生を始めるときに読み取り、つながっていない方は `light_*_leds=0` と同じ扱いにします。そのピン（リングは GPIO18、テープは GPIO13）は使わず、電流の上限（`light_limit`）の計算にも含めません。
- どちらもつながっていなければ、`lss-light` を起動しません（画面の色の読み取りもしません）。
- 検出線をつないでいない LED も「つながっていない」と見なして、光らせません。検出線なしで使うときは、LSS 側で検出のピン（16番か35番）を GND のピンにつないでおきます。
- 検出線を読めなかったとき（GPIO を読めないカーネルなど）は、これまでどおり、つながっているものとして扱います。
- USB でつないでいる間は、`LSS-Settings.exe` が数秒ごとに LSS に問い合わせ、つながっていない方の HALO / ABYSS を灰色にして、設定できなくします（`lss-player --live` の `leds`）。LSS をつないでいないとき（と、ブラウザで開いたとき）は分からないので、両方とも表示します。
- `Config.txt` の `light_ring_leds` / `light_tape_leds` は LED の数です。`0` にすると、つながっていても光らせません。
- `lss-light` が LED を使えずに止まっても、動画の再生は続きます。

### 仕組み

- `video` のリングかテープがあるときは、`lss-light` が1秒に10回、画面を 32×64 に縮めて読み取り（GPU のスナップショット機能）、それぞれの範囲（横いっぱいの帯）の平均の色を LED に出します。読み取りは1回で、リングとテープの範囲は同じ画像から計算します。リング（またはテープ）の LED は、すべて同じ色になります。新しい色には、約0.2秒かけてなめらかに変わります。
- `rainbow` は、1秒に30回、LED を1個ずつ違う色で更新します。虹の色も、画面の色と同じに見えるように、ガンマ補正をかけて出します。
- `video` がないとき（`rainbow`、指定色と消灯だけのとき）は、画面を読み取りません。指定色だけなら、指定色になったあとは LED の更新を1秒に1回に減らします。リングとテープの両方が `off` なら、LED を消して `lss-light` は終わります。
- 平均は光の量で計算します（動画のガンマ補正を外してから平均する）。画面の半分が白、半分が黒なら、LED は白の約半分の明るさになります。
- 最初の動画が動き出したらすぐに点灯し（約0.4秒かけてふわっと明るくなる）、停止するときに消灯します。起動画面の間と、USB ストレージモードでは点灯しません。
- `fit=letterbox` の黒い帯も平均に含みます。
- LED のデータは PWM と DMA（チャンネル10）で送ります（[rpi_ws281x](https://github.com/jgarff/rpi_ws281x)）。リングは GPIO18（PWM チャンネル0）、テープは GPIO13（PWM チャンネル1）から同時に出します。`0` にした方のピン（リングは GPIO18、テープは GPIO13）は使いません。PWM のクロックは CPU や GPU の速度に左右されないため、`ondemand` で速度が変わっても色は乱れません。SPI のクロックは GPU の速度に連動するので、SPI では送っていません。
- 動画の再生を優先するため、`lss-light` は低い優先度（nice 10）で動きます。

### 配線

| Pi Zero W のピン | つなぐ先 |
| --- | --- |
| 2番（5V） | リングの `5V+`（と 74AHCT125 の VCC） |
| 4番（5V） | テープの 5V |
| 14番（GND） | リングの `GND`（と 74AHCT125 の GND） |
| 34番（GND） | テープの GND |
| 12番（GPIO18） | リングの `IN`（基板によっては `N` と表記）。330Ω 程度の抵抗を間に入れる |
| 33番（GPIO13） | テープのデータ（`DIN` など）。330Ω 程度の抵抗を間に入れる |
| 16番（GPIO23） | リングの検出線。リング側（プラグの中かリングの近く）で、リングの `GND` につなぐ。1kΩ 程度の抵抗を間に入れる |
| 35番（GPIO19） | テープの検出線。テープ側で、テープの GND につなぐ。1kΩ 程度の抵抗を間に入れる |
| 6・8・10番 | シリアルコンソール（GND・TX・RX）。LED には使わない |

- リングの `OUT` はつなぎません。
- 検出線は、LED と一緒に抜き差しされるように、LED と同じコネクターに通します（リングは 12・14・16番が並んでいるので、3ピンのコネクターにまとめられます）。検出線は 3.3V の入力なので、5V につながないでください。間の抵抗は、間違って 5V につないだときの保護です。
- 検出線のプルアップは、ファームウェアの `config.txt` の `gpio=19,23=ip,pu` で、起動直後にかけています（`board/tt_rpi/post-image.sh`）。
- Pi の信号は 3.3V です。5V で動かす WS2812B は 3.5V 以上を「1」と読む仕様なので、そのままでは不安定になることがあります。安定させるには、5V で動かすレベル変換 IC（74AHCT125 など）を間に入れます。74AHCT125 は1個に4回路あるので、リングとテープの2本を1個で変換できます。
  - 1A に GPIO18、1Y から抵抗を通してリングの `IN` へ。2A に GPIO13、2Y から抵抗を通してテープのデータへ。
  - 1OE・2OE は GND へ。使わない 3A・4A・3OE・4OE も GND へ。
- リングとテープのそれぞれの近くで、5V と GND の間に 1000µF 程度の電解コンデンサーを入れます。

### 電源

- WS2812B は1個で最大約60mA（白・最大の明るさ）流れます。リング40個では約2.4A です。テープの最大電流は、商品の仕様（W/m）で確かめてください。
- Pi Zero の 5V ピンは USB の電源入力に直接つながっていて、電流の制限がありません。LED の電流は、そのまま USB ケーブルと Micro USB コネクターを通ります。
- `lss-light` はリングとテープを合わせた電流を色から見積もり、`light_limit`（初期値 1000mA）を超えないように、両方を同じ割合で暗くします。見積もりはテープも含め、LED 1個の1色あたり最大20mA で計算します。消灯中の LED にも1個あたり1mA 弱流れますが、これは含みません。
- 電源アダプターは 5V 3A 程度のものを使ってください。`light_limit` は、アダプターの容量から Pi（約0.25A）と、同じアダプターから給電するならディスプレイの分を引いた値以下にします。

### 動作の確認

シリアルコンソールの `/run/lss-player.log` に、次の行が出ます。

```
lss-light: ring: 40 LEDs, video, 100%, screen 0-50%; tape: 56 LEDs (grb), ff8000, 50%; limit 1000 mA
```

検出線の読み取り結果も出ます（`1` がつながっている）。

```
light: plugged in: ring 1 (GPIO23), tape 0 (GPIO19)
```

リングもテープもつながっていないとき（または `light_ring_leds=0` と `light_tape_leds=0` の両方を設定したとき）は `lss-light` を起動せず、`light: no LEDs` と出ます。

LED を使えなかったときは、`lss-light: LEDs: ...` の行に理由が出ます。

## SD カードの構成

| # | ラベル | 形式 | サイズ | 中身 |
| --- | --- | --- | --- | --- |
| 1 | （なし） | FAT | 64MB | ファームウェア、カーネル、`config.txt` |
| 2 | （なし） | ext4 | 160MB | Linux 本体 |
| 3 | `LSS_VIDEO` | FAT32 | 3GB | `LSS-Settings.exe`、`Readme.txt`、`Config/`（`Config.txt`、`settings.html`）、`Videos/`（動画） |

イメージ全体は約 3.5GB です。4GB 以上の SD カードに書き込めます。

### SD カードへの書き込み

電源を抜いて終わらせても SD カードが壊れにくいように、Linux は SD カードに書き込みません。

- **再生モード:** 3つの領域をすべて読み取り専用でマウントします。ログなどはメモリ上（`/tmp`、`/run`）に置き、電源を切ると消えます。
- **USB ストレージモード:** 動画領域に書き込むのは PC だけです。Linux 本体と boot 領域は、再生モードと同じく読み取り専用です。

シリアルコンソールからファイルを書き換えるときは、一時的に書き込み可能にしてから元に戻します。

```bash
mount -o remount,rw /
```

```bash
mount -o remount,ro /
```

boot 領域（`/boot`）も同じ方法で書き込み可能にできます。

## イメージのビルド

### GitHub Actions（推奨）

1. GitHub の Actions タブで「Build LSS Pi Zero image (experimental)」を開き、Run workflow を押す
2. 完了したら、成果物 `lss-pi-zero-image` の `sdcard.img.xz` をダウンロードする（保存期間は7日）
3. Raspberry Pi Imager などで SD カードに書き込む（圧縮されたままで書き込めます）

ビルドは約30分です（はじめは約2時間）。速くするために、次のようにしています。

- **CPU をすべて使う:** `make` に `-j` を付けません。付けると、Buildroot はパッケージを合わせてその数の並列でしか作りません。
- **キャッシュ:** Buildroot がダウンロードするソース（`dl/`）と、コンパイル結果のキャッシュ（ccache）を、GitHub Actions のキャッシュに残し、次のビルドで使います。
- **ツールチェーン:** gcc や glibc をビルドせず、Bootlin の既製のツールチェーン（armv6-eabihf、glibc、bleeding-edge 2020.08-1: gcc 10.2、glibc 2.32、カーネルヘッダ 5.4）を使います。
- **カーネル:** 使わない機能を外しています（「カスタマイズ」のカーネルの機能）。
- **パッケージ:** 再生に使わないパッケージ（openssl、libgcrypt、libcec、fontconfig、libdrm、pixman、mpg123 など）を入れていません。

### 手元でビルドする場合

Ubuntu 22.04 で、`.github/workflows/build-lss.yml` の「Install dependencies」と同じパッケージを入れてから実行します。

```bash
git clone https://github.com/y-nakao0202/Raspberry-Pi-Video-Looper
git clone --depth 1 --branch 2021.11 https://github.com/buildroot/buildroot.git
cp -a Raspberry-Pi-Video-Looper/board/tt_rpi buildroot/board/
cp Raspberry-Pi-Video-Looper/configs/rpi0w_tt_defconfig buildroot/configs/
chmod 755 buildroot/board/tt_rpi/rootfs-overlay/etc/init.d/S*
make -C buildroot BR2_EXTERNAL="$PWD/Raspberry-Pi-Video-Looper/external" rpi0w_tt_defconfig
make -C buildroot
```

完成したイメージは `buildroot/output/images/sdcard.img` です。起動スクリプトは git 上で実行権限なしになっているため、`chmod` の行を省くと起動時に動きません。

`BR2_EXTERNAL` は、LSS 独自のパッケージ（`external/`）を Buildroot に読み込ませる指定です。1回目の `make` で覚えるので、2回目からは要りません。

## カスタマイズ

- **起動ロゴ:** ロゴは2つのファイルで表示しています。両方を同じロゴにそろえてからビルドしてください。
  - `board/tt_rpi/psplash-logo.png`: 起動画面（psplash）用の透過 PNG
  - `board/tt_rpi/linux-logo.png`: カーネルが先に出すロゴ。psplash の画像から次のコマンドで作ります（ImageMagick が必要）。ロゴのサイズが 404×224 以外なら、余白の量を計算し直す必要があります。

    ```bash
    cd board/tt_rpi
    convert psplash-logo.png -channel A -threshold 0 +channel -background black -alpha remove -alpha off -gravity east -extent 420x224 -gravity north -extent 420x544 -strip PNG24:linux-logo.png
    ```

    余白は、カーネルと psplash でロゴが同じ位置に出るように付けています（画面 440×1920 の場合）。カーネルのロゴは224色までです。
- **起動画面の色:** 背景やバーの色は `board/tt_rpi/patches/psplash/` のパッチで決めています。
- **omxplayer:** `board/tt_rpi/patches/omxplayer/` のパッチで `--start-paused` を加えています（「動画の切り替え」）。
- **画面の解像度:** `board/tt_rpi/post-image.sh` の `hdmi_timings` と、`board/tt_rpi/rootfs-overlay/usr/bin/lss-player` の `WIN=0,0,440,1920` を合わせて変更します。
- **カーネルの機能:** Raspberry Pi の標準設定（`bcmrpi_defconfig`）に、`board/tt_rpi/linux-lss.config` を重ねています（`BR2_LINUX_KERNEL_CONFIG_FRAGMENT_FILES`）。
  - 標準設定は、Pi につなぐかもしれないあらゆる機器のために、約1,700の機能をモジュールとして作ります。カーネルのビルドだけで 26〜35分かかっていました。
  - LSS で使わない分野を外しています: サウンド、カメラ・テレビチューナー・V4L2、KMS（vc4）、Wi-Fi、Bluetooth、パケットフィルタなどのネットワーク機能、USB のホスト側の機器（USB メモリ、キーボードなど）、入力機器、センサー、RTC、ext4・vfat 以外のファイルシステム。
  - 使う機能は残しています: SD カード、ext4、vfat（`nls_utf8` は組み込み）、フレームバッファとコンソール、VCHIQ とメールボックス（omxplayer、lss-light）、`/dev/mem`、シリアルコンソール、USB ガジェット（`dwc2`、`g_acm_ms`、`g_mass_storage`）。
  - 機器や機能を足すときは、このファイルから該当する行を消してください。

## シリアルコンソール

UART（ttyAMA0、115200bps）にログインできます。USB シリアル変換器は 3.3V のものを使ってください。配線は [`_assets/USB-serial-wiring.png`](_assets/USB-serial-wiring.png) を参照してください。

起動を速くするため、起動中のカーネルのメッセージは警告以上だけをシリアルに出します（起動オプション `quiet`）。すべてのメッセージは、ログイン後に `dmesg` で確認できます。

root のパスワードは `root` です。

## 主なファイル

| ファイル | 役割 |
| --- | --- |
| `configs/rpi0w_tt_defconfig` | Buildroot の設定（Pi Zero W 用） |
| `board/tt_rpi/post-image.sh` | ファームウェアの `config.txt` と `cmdline.txt`、動画領域（`LSS_VIDEO`）を作り、SD イメージを組み立てる |
| `board/tt_rpi/genimage0.cfg` | SD カードのパーティション構成 |
| `board/tt_rpi/linux-lss.config` | カーネル設定の差分。使わない機能を外す |
| `board/tt_rpi/Readme.txt` | 動画領域に入る利用者向けの説明 |
| `board/tt_rpi/video-config.txt` | 動画領域に入る再生設定（`Config.txt`）の初期ファイル |
| `board/tt_rpi/settings.html` | 動画領域に入る設定画面。PC のブラウザで `Config.txt` を編集する |
| `board/tt_rpi/lss-logo.png` | LSS のロゴ。設定画面の左上に表示する（`settings.html` に埋め込んである。差し替えたら埋め込み直す） |
| `tools/lss-settings/` | 設定画面を専用ウィンドウで開く Windows アプリ（`LSS-Settings.exe`）。ビルドで作り、動画領域に入れる。アイコンは `make-icon.py` で描く。`LiveLink.cs` が LSS の USB シリアルポートに設定を送る |
| `tools/demo-video/make-demo.js` | 設定画面のデモ映像から、LSS で流すデモ動画（`/usr/share/lss/demo.mp4`）を作る |
| `board/tt_rpi/rootfs-overlay/etc/init.d/S02psplash` | 起動画面の表示 |
| `board/tt_rpi/rootfs-overlay/etc/init.d/S90usb-storage` | USB ストレージモードと再生モードの判定。USB ストレージモードでは `lss-player --live` も起動する |
| `board/tt_rpi/rootfs-overlay/etc/init.d/S91omxplayer` | 動画領域のマウントと、再生の開始 |
| `board/tt_rpi/rootfs-overlay/usr/bin/lss-player` | 動画を番号順（またはランダム）に再生し、再生できない動画を飛ばす。`Config.txt` を読む。`--live` で `LSS-Settings.exe` の設定を LSS に映す |
| `board/tt_rpi/rootfs-overlay/etc/fstab` | 各領域のマウント設定（読み取り専用） |
| `external/` | LSS 独自の Buildroot パッケージ（`BR2_EXTERNAL`） |
| `external/package/lss-light/src/lss-light.c` | LED リングとテープを、画面の色や指定の色で光らせる |
| `external/package/rpi-ws281x/` | LED を動かすライブラリ（rpi_ws281x）のビルド設定 |
| `.github/workflows/build-lss.yml` | イメージをビルドする GitHub Actions |

`configs/rpi4_tt_defconfig` と `board/tt_rpi/genimage4.cfg` は元リポジトリの Raspberry Pi 4 用設定です。LSS では使っていません。
