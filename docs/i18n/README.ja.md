<p align="center"><img src="../../packaging/linux/io.github.Keyaku.OpenGroove.svg" alt="OpenGroove" width="128"></p>

<div align="center">

🇬🇧 [English](../../README.md) · 🇫🇷 [Français](README.fr.md) · 🇩🇪 [Deutsch](README.de.md) · 🇮🇹 [Italiano](README.it.md) · 🇪🇸 [Español](README.es.md) · 🇯🇵 **日本語**

</div>

# OpenGroove

1998年に PlayStation で発売されたダンスバトルゲーム『バスト・ア・ムーブ』（海外版タイトル：*Bust a Groove*）のための、オープンソースのエンジンです。お手持ちのディスクから、現代のパソコンやスマートフォンでゲームを動かします。オリジナルをできるだけ忠実に再現し、そのうえで PC 向けの設定を加えています。

[![GitHub からダウンロード](https://img.shields.io/badge/%E3%83%80%E3%82%A6%E3%83%B3%E3%83%AD%E3%83%BC%E3%83%89-GitHub-181717?style=for-the-badge&logo=github)](https://github.com/Keyaku/OpenGroove/releases/latest)
[![Obtainium で入手](https://img.shields.io/badge/Android-Obtainium-6750a4?style=for-the-badge&logo=android&logoColor=white)](https://apps.obtainium.imranr.dev/redirect?r=obtainium://add/https://github.com/Keyaku/OpenGroove)
[![Flatpak](https://img.shields.io/badge/Linux-Flatpak-4a90d9?style=for-the-badge&logo=flatpak&logoColor=white)](https://github.com/Keyaku/OpenGroove/releases/latest)

> **OpenGroove にはゲームのデータは一切含まれていません。** 遊ぶには、オリジナルのディスクをご自身でお持ちである必要があります。このページの数枚のスクリーンショットを除き、このリポジトリにも、配布ファイルにも、ゲームから取り出したものは何も含まれていません。
>
> OpenGroove はゲームの権利者とは無関係であり、その承認を受けたものではありません。「Bust a Groove」は権利者の商標です。

## 目次

- [機能](#機能)
- [スクリーンショット](#スクリーンショット)
- [対応ディスク](#対応ディスク)
- [システム要件](#システム要件)
- [はじめかた](#はじめかた)
- [操作方法](#操作方法)
- [不具合の報告と質問](#不具合の報告と質問)
- [自分でビルドする](#自分でビルドする)
- [このエンジンを支える調査](#このエンジンを支える調査)
- [開発に参加する](#開発に参加する)
- [ライセンス](#ライセンス)

## 機能

OpenGroove は、オリジナルを解析した結果をもとに書き起こした新しいエンジンです。お持ちのディスクのコピーからゲームのファイルを読み込み、PlayStation と同じように動かします。

- **ゲームのすべて**： オープニング、1人用モード、対戦、練習、Dance View、エンディング、スタッフクレジットまで。スコアの計算、対戦相手、カメラワーク、音楽、効果音もオリジナルどおりです。
- **3つのバージョン**： ヨーロッパ版、北米版、日本版に対応し、それぞれ本来の速度と画面レイアウトで動作します。ヨーロッパ版と北米版のディスクでは、英語、フランス語、ドイツ語、イタリア語、スペイン語を選べます。
- **初期設定はオリジナルの見た目**： 本体と同じ解像度、くっきりしたドット、色のディザリング。設定で、高解像度、ワイド画面、より滑らかな投影、高フレームレートにも切り替えられます。
- **3種類のレンダラー**： ソフトウェア、OpenGL、Vulkan。オプションでシェーダー効果（セルシェーディング、ブラウン管テレビ風）も選べます。ソフトウェアレンダラーは、特に解像度を上げるほど CPU の負荷が大きいため、初期設定では表示されません。ハードウェアレンダラーは、できるだけ多くの処理を GPU に任せるように作られています。
- **どんな操作にも対応**： キーボード、マウス、タッチ、ゲームパッドに対応。画面にはそのコントローラーのボタン表示が出て、ほぼすべてのボタンを割り当て直せます。
- **押した順にハイライト**： バスト・ア・ムーブ2 にならったオプションで、入力済みのステップが暗くなり、残りのステップが目立ちます。
- **セーブスロット6つ**（オートセーブ付き）。
- **2台で対戦（ベータ版）**： Bluetooth、ローカルネットワーク、インターネット経由で、2台の端末による対戦。フレンド同士で、サーバーは不要です（[Netplay](../manual/netplay.md)）。まだ一部しかテストできていないため、不具合があります。見つけたらご報告ください。
- **RetroAchievements（ベータ版）**： サイトにあるこのゲームの実績を、自分のアカウントでカジュアルモードで獲得できます（[RetroAchievements](../manual/retroachievements.md)）。今のところ北米版ディスクのみ対応です。欧州版と日本版のディスクには、サイト側でまだ実績セットが関連付けられていません。Linux、Android、Windows 対応。
- **MOD**： 自作のダンサーやステージ、glTF モデル、翻訳、Lua スクリプト。

## スクリーンショット

同じラウンドの同じ瞬間の、エミュレーター pcsx-redux で動作するオリジナルの PlayStation 版（左）と、より高品質なグラフィックの OpenGroove（右）。

![Xbox のボタン表示](../images/compare-kity.jpg)

![Steam Deck のボタン表示](../images/compare-pink.jpg)

描画の見た目：本体のディザリング、ディザリングなし、ブラウン管テレビ風シェーダー。

![ディザリングあり（左）となし（中央）、ブラウン管テレビ風シェーダー（右）](../images/looks.jpg)

ワイド画面で、DualSense コントローラー。

![ワイド画面のソロと DualSense のボタン表示](../images/dualsense.jpg)

## 対応ディスク

| バージョン | 型番 | 言語 |
|---|---|---|
| ヨーロッパ版（PAL） | SCES-01313 | 英語、フランス語、ドイツ語、イタリア語、スペイン語 |
| 北米版（NTSC-U） | SCUS-94263 | ディスクには英語とスペイン語。エンジンではヨーロッパの5言語すべてを選べます |
| 日本版 | SLPS-01232 | 日本語（メニューは英語） |

上記以外の型番のディスク（再販版など）には対応していません。また、『バスト・ア・ムーブ 2』にも（今のところ）対応していません。土台が同じかどうかは不明です。

ディスクは、PS1 の吸い出しで一般的な、すべてのトラックを含む `.cue` / `.bin` 形式で吸い出してください。
通常の `.iso` 形式には音楽もムービーも含まれません。その場合、音楽とムービーなしで動作し、警告が表示されます。

## システム要件

| | 最低要件 |
|---|---|
| **システム** | Linux（x86-64）、Windows 10 または 11（x86-64）、macOS 11（Apple シリコンまたは Intel）、Android 5.0、iOS 11。 |
| **グラフィックス** | ソフトウェアレンダラーなら不要。OpenGL 3.3、OpenGL ES 3.0 または ES 2.0（ES 2.0 ではシェーダー効果は使えません）、もしくは Vulkan 1.3。 |
| **メモリ** | RAM 約 150 MB、ビデオメモリは解像度に応じて 50〜150 MB（8K でも確認済み）。ディスクイメージの取り込みはパック作成中に RAM 約 220 MB を使います。RAM が 512 MB 未満の端末では、パソコンでパックを作ってそのパックを取り込んでください（[手順](../manual/platforms.md#android)）。 |
| **ストレージ** | プログラム（アプリ）に約 15 MB、パックとして取り込んだゲームに約 200 MB。ディスクの取り込み中は 500 MB の空きが必要です。 |
| **ディスク** | ご自身で吸い出した[対応ディスク](#対応ディスク)のデータ。 |

エンジンは全体としてよく最適化されており、2016年のスマートフォンでも 720p60 で動作します。ローエンドのハードウェア（シングルボードコンピューター、古いスマートフォン）では、まだ測定していません。

| システム | 状態 | 動作確認環境 |
|---|---|---|
| Linux | 対応 | AMD のグラフィックス（単体 GPU・内蔵 GPU）、3つのレンダラーすべて |
| Steam Deck | 動作する見込み（Linux 版） | Steam Deck 実機では未確認 |
| Windows | 試験的、署名なし | Linux 上の Proton でのみ確認 |
| macOS | 試験的、署名なし | Apple M1（8 GB） |
| Android | 対応（arm64、armv7、x86、x86-64） | GPD XD+（Android 16、arm64、PowerVR） |
| iOS | 試験的、署名なし | iPhone 7（iOS 15） |

ここにない環境で試した方は、動いた場合も動かなかった場合も、ぜひ[動作報告](https://github.com/Keyaku/OpenGroove/issues/new?template=3_compatibility.yml)をお送りください。Intel、NVIDIA、Adreno、Mali のグラフィックスでの報告は特に歓迎します。

## はじめかた

### インストール

お使いのシステム用のファイルを[最新リリース](https://github.com/Keyaku/OpenGroove/releases/latest)からダウンロードしてください。

| システム | ダウンロード | 次の手順 |
|---|---|---|
| Linux | `…-linux-x86_64.tar.gz` | 任意の場所に展開し、`bin/bust_a_groove` を実行します |
| Linux（Flatpak） | `…-linux-x86_64.flatpak` | ファイルを `flatpak install --user` でインストールします |
| Windows | `…-windows-x86_64.zip` | 展開して `bin\bust_a_groove.exe` を実行します |
| macOS | `…-macos-arm64.zip` または `…-macos-x86_64.zip` | `OpenGroove.app` を「アプリケーション」フォルダに移動します |
| Android | `…-android.apk` | インストールするか、[Obtainium](https://obtainium.imranr.dev/) で更新を追跡します |
| iOS | `…-ios.ipa` | サイドロードでインストールします（AltStore Classic、SideStore、TrollStore）。[AltStore ソース](https://github.com/Keyaku/OpenGroove/releases/latest/download/altstore-source.json)を追加すると更新も受け取れます |

Windows 版、macOS 版、iOS 版は署名されていないため、初回起動時にシステムが警告を表示します。各システムでの手順、署名のないアプリの開き方、お手持ちのディスクから別の端末向けにすぐ遊べるパッケージを作る方法は、「[インストール](../manual/installing.md)」をご覧ください。

### 初回起動

1. OpenGroove を起動します。ディスクを指定するための小さなウィンドウが開きます。右上のプルダウンメニューで言語を選べます。
2. ディスクの `.cue`（または `.bin`）をウィンドウにドラッグ＆ドロップするか、「参照…」ボタンを押します。
3. ゲームの取り込みは最初の1回だけで（約1分）、終わるとゲームが始まります。次回からはそのままゲームが起動します。

Android では、初回起動時にファイル選択画面が開くので、ディスクの `.bin` を選んでください。iOS では、パソコン版で作成したパックをコピーします（「[インストール](../manual/installing.md)」）。

複数のバージョンのディスクをお持ちなら、同じ手順でそれぞれ取り込めます。切り替えは「オプション」>「システム」>「ゲームデータ」で行います。

## 操作方法

| | |
|---|---|
| **キーボード** | 矢印キーで移動、スペース・Z・X・C キーがダンス用の4つのボタン、Enter で決定、Esc で戻る、P で一時停止です。1台のキーボードを2人で使うこともできます。 |
| **コントローラー** | ゲームパッドを接続するだけで使えます。画面にはそのコントローラーのボタン表示が出るはずです。 |
| **マウスとタッチ** | メニューはマウスポインターや指でも操作できます。 |

キーとボタンはすべて「オプション」>「操作」で変更できます。

## 不具合の報告と質問

- **不具合がある、またはオリジナルと動作が違う：** [不具合報告](https://github.com/Keyaku/OpenGroove/issues/new?template=1_bug.yml)を作成してください。
- **アイデア：** [改善の提案](https://github.com/Keyaku/OpenGroove/issues/new?template=2_improvement.yml)を作成してください。
- **質問やサポート：** [Discussions](https://github.com/Keyaku/OpenGroove/discussions) へどうぞ。
- **セキュリティ上の問題：** [`SECURITY.md`](../../SECURITY.md) の手順に従って、非公開で報告してください。

ログは、ゲームを起動した端末に出力されます。報告に書くバージョンは `bust_a_groove --version` で確認できます。各システムでの設定とセーブデータの保存場所は「[インストール](../manual/installing.md#where-things-are-kept)」をご覧ください。

## 自分でビルドする

C11 コンパイラー、`make`、SDL3、Vulkan のヘッダーが必要です。最初のビルドでは Vulkan レンダラーのシェーダーコンパイラー glslang も取得してビルドするため、CMake、C++17 コンパイラー、Python 3 が要ります（`make VULKAN=0` ならどれも不要です）。

```sh
cd engine
make -j                          # build/bust_a_groove をビルド
./build/bust_a_groove            # 実行
make test-nodata                 # ゲームデータ不要のテスト
```

「[ビルド](../manual/building.md)」では、システムごとの依存関係、CMake、リリースビルド、クロスコンパイルを説明しています。それ以外は[マニュアル](../manual/README.md)をご覧ください。

## このエンジンを支える調査

このリポジトリには、エンジンの土台となったリバースエンジニアリングの成果も収めています。

| ディレクトリ | 内容 |
|---|---|
| [`engine/`](../../engine/README.md) | C11 で書かれたエンジン：ソースコード、コンテンツスクリプト、テスト。 |
| [`docs/manual/`](../manual/README.md) | エンジンのドキュメント：ビルド、実行、アーキテクチャ、コンテンツ、MOD。 |
| [`.claude/docs/`](../../.claude/docs/README.md) | 調査記録：ゲームの仕組みと、エンジンがそれをどう再現しているか。各事実の根拠となるデータ付き。 |
| [`decomp/`](../../decomp/README.md) | オリジナルのコードを読みやすい C で再構築したもの。シンボル表とバージョン間の対応表を含みます。 |
| [`tools/`](../../tools/README.md) | 調査とメンテナンス用のツール：ディスクからの抽出、モデルのエクスポート、エミュレーターのトレース、各種チェック。 |

## 開発に参加する

コード、調査、お使いの環境での動作確認、翻訳など、どんな形の協力も歓迎します。まず [`CONTRIBUTING.md`](../../CONTRIBUTING.md) をお読みください。何よりも、ゲームから取り出したものは絶対にコミットしないでください。[行動規範](../../CODE_OF_CONDUCT.md)はすべての場で適用されます。

## ライセンス

Copyright (C) 2026 António Sarmento and the OpenGroove contributors.

OpenGroove は [GNU 一般公衆利用許諾書（GPL）バージョン 3 以降](../../LICENSE)のもとで公開されているフリーソフトウェアです。このライセンスが適用されるのはこのリポジトリのコードとドキュメントだけで、オリジナルのゲームや、そこから取り出したものには適用されません。サードパーティのコンポーネントとそのライセンスは [`NOTICE.md`](../../NOTICE.md) に記載しています。
