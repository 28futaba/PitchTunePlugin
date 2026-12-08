# PitchTunePlugin (ARA 2.0 手動ピッチ＆タイミング補正 VST3 プラグイン)

JUCE 8 と Celemony ARA 2.0 SDK を用いて開発されたオフライン手動ピッチ＆タイミング補正 VST3 プラグインです。
※AI製(Gemini Neon)です。

---

## 🌟 主な特徴 (v1.3.0)

- **統合タイミング調整 & 1 パス WSOLA エンジン (`AraTimePitchEngine`)**
  - **ピッチ変更・タイミング移動／伸縮・サンプルレート変換を 1 パスで同時処理**: 2 重加工による音質劣化を防ぎ、出力レイテンシ **0ms**・ステレオ L/R 完全位相同期を実現。
  - **非破壊タイムワープマップ**: 各ノートの開始／終了タイミングを自由に移動・伸縮でき、前後の息・子音区間も滑らかに追従。レガートで隣接したノート境界は連動伸縮します。
  - **原音保持設計**: 長さを変えずにスライドしただけのノート内部や未編集箇所は単一タップでそのまま再生するため、余計なストレッチ劣化が発生しません。
  - **DAW テンポ連動の小節・拍グリッド＆スナップ**: ホストの BPM・拍子に連動した小節／拍グリッドを表示し、`Snap`（`Off` / `1/4` / `1/8` / `1/16`）でリズム合わせが可能（`Alt` キーを押しながらドラッグで一時スナップ解除）。
- **ハイブリッド操作 UI (`Pitch` / `Timing` モード + 左右端ドラッグ伸縮)**
  - ヘッダーの **`Pitch` / `Timing`** ボタンで編集モードを切替可能。
  - **どちらのモードでも**ノートの左右端（端 7px・`↔` カーソル）をドラッグして発音開始・語尾の長さを伸縮できます。
  - **`Pitch` モード**: ノート中央を上下ドラッグで半音移動、`Alt + ドラッグ` でセント微調整。
  - **`Timing` モード**: ノート中央を左右ドラッグで発音タイミングをそのまま前後移動。
  - **右クリック**: クリック位置でノートを手動 2 分割 / **`Shift + 右クリック`**: 隣接ノートと結合。
  - **ダブルクリック**: 現在モードの編集内容（ピッチまたはタイミング）をリセット（未編集ならもう一方もリセット）。
  - **`Ctrl + マウスホイール`**: カーソル位置を中心に横ズーム（30px/s〜600px/s）。
  - **`Center` スライダー (0〜100%, 初期値 50%)** / **`Re-Analyze` ボタン**。
- **高音質ピッチ解析 & ロックフリー描画**
  - ゼロ交差率（ZCR）による息・歯擦音のリジェクト、5 フレームメディアンフィルタを含む 3 パス解析でオクターブ飛びを抑制。
  - ノート始端／終端の Hann エンベロープ（45ms / 35ms）と 18ms スムージングで自然な発音遷移。
  - `notesVersion` によるロックフリー UI 描画キャッシュにより、エディタ表示中・ホバー中もオーディオ処理と競合しません。
- **ARA 2.0 完全対応 & Cakewalk SONAR 互換**
  - Cakewalk SONAR / Studio One / Reaper / Cubase / Logic Pro 等の ARA 2.0 対応 DAW と同期。
  - ARA アーカイブ v3 でピッチ・分割・結合・タイミング編集内容をプロジェクト保存／復元（v1.0.0〜v1.2.3 のプロジェクトと後方互換）。
  - 非有限値（`NaN` / `Inf`）のガードを全段に組み込み、ARA 非対応 DAW でもリアルタイム自動補正として動作します。

---

## 📂 ファイル構成

- `Source/PluginProcessor.h` / `Source/PluginProcessor.cpp`:
  - `juce::AudioProcessorARAExtension` を継承したメインプロセッサ（`Snap` パラメータ・ホスト BPM/拍子同期）。
  - `PitchTunePluginPlaybackRegion`: 3 パス解析、区分線形タイムワープマップ、タイミング編集・リセット、ブロック単位ワープ＆ピッチ計算。
  - `PitchTunePluginPlaybackRenderer`: 持続的 `BufferingAudioReader`＋単一パス `AraTimePitchEngine` レンダリング（キャッシュ待ち再同期・4ms フェードイン）。
  - `PitchTunePluginDocumentController`: ドキュメント統括、ARA アーカイブ v3 保存・復元、バックグラウンド解析。
- `Source/PluginEditor.h` / `Source/PluginEditor.cpp`:
  - `Pitch` / `Timing` モード切替、`Snap` セレクタ、`Center` スライダー、`Re-Analyze` ボタンを備えたリサイズ可能な GUI。
- `Source/PianoRollComponent.h` / `Source/PianoRollComponent.cpp`:
  - DAW テンポ連動小節・拍グリッド、スナップ付きタイミング移動＆左右端伸縮、ホバーハンドル表示、ロックフリー描画。
- `Source/PitchDetector.h` / `Source/PitchDetector.cpp`: YIN ベース F0 推定＋ZCR 無声音除去エンジン。
- `Source/PitchShifter.h` / `Source/PitchShifter.cpp`: `AraTimePitchEngine`（単一パス統合ピッチ＋タイムワープ WSOLA）およびフォールバック用 `PitchShifter`。
- `Source/ARALibraryIncludes.cpp`: JUCE 8 標準バンドルとの重複リンク警告を防ぐ ARA SDK スタブ。
- `install_vst3.bat`: ビルド済み VST3 をシステム共通 VST3 フォルダへコピーするインストーラー。

---

## 🛠️ ビルド方法

### 必要環境
- Windows 10 / 11 (x64)
- Visual Studio 2022 / 2026 (MSVC C++17)
- JUCE 8.0.14 以降
- ARA SDK 2.3.0 (`C:\SDKs\ARA_SDK` または任意の配置先)

### ビルド手順
1. Projucer で `PitchTunePlugin.jucer` を開いて保存、または Visual Studio / MSBuild で `Release | x64` をビルドします：
```powershell
MSBuild.exe Builds\VisualStudio2026\PitchTunePlugin.sln /p:Configuration=Release /p:Platform=x64
```
出力先: `Builds\VisualStudio2026\x64\Release\VST3\PitchTunePlugin.vst3`

---

## 📄 ライセンス・著作権表示 (License & Notices)

本プロジェクトのソースコードは **[GNU General Public License v3.0 (GPL-3.0)](LICENSE)** の下で公開されています。

| コンポーネント | 著作権者 | ライセンス | 備考 |
|---|---|---|---|
| **PitchTunePlugin (本プロジェクト)** | Copyright (c) 2026 28futaba | **GPL-3.0** | 完全なソースコードを本リポジトリで公開しています。 |
| **JUCE 8** | Copyright (c) 2024 Raw Material Software Limited / PACE Anti-Piracy, Inc. | **AGPL-3.0** / 商用ライセンス | オープンソース版 JUCE 8 に準拠。 |
| **Celemony ARA SDK** | Copyright (c) Celemony Software GmbH | **Apache 2.0** | 詳細は [NOTICE](NOTICE) を参照してください。 |
| **Steinberg VST3 SDK** | Copyright (c) 2025 Steinberg Media Technologies GmbH | **MIT** | GPL-3.0 と互換。 |

- **VST** は Steinberg Media Technologies GmbH の登録商標、**ARA** は Celemony Software GmbH の登録商標です。
- ビルド済みバイナリの配布時は GPL-3.0 / AGPL-3.0 に従い、完全なソースコード（https://github.com/28futaba/PitchTunePlugin ）へのアクセスを提供してください。
