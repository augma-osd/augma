# Augma

[English](README.md) | **日本語** | [中文](README.zh.md)

Augma は、ライブテレビ放送向けの透過 Wayland テレビ OSD（オンスクリーンディスプレイ）フレームワークおよびコンポジタです。チャンネル選局、番組表（EPG）情報、日本語放送字幕（ARIB STD-B24 / STD-B62）、リモコン入力、デバイス設定などの機能を提供します。

- **コンポジタ (`augma-compositor`)**: `wlroots` ベースの軽量 Wayland コンポジタ。透過 `ARGB8888` オーバーレイ（`wlr-layer-shell-v1` および `xdg-shell`）に対応しています。
- **OSD (`augma-osd`)**: Cairo / Pango を用いたダブルバッファ描画の OSD アプリケーション。TV バックエンド、プレーヤー、データ放送、デバイスモジュールをプラグイン形式で切り替え可能です。
- **同梱プロファイル**: `generic`（汎用 Linux）、`desktop-dev`（ネスト開発用）、`preview`（ヘッドレス描画）、`sharp-4sc00as1`（Sharp 4S-C00AS1 / XCode6 向け）。

## クイックスタート

ビルドには Meson、Ninja、Cairo、Pango、JSON-C、`augma-protocol` が必要です。Linux での実機・Wayland ビルドには Wayland および `wlroots`（0.15/0.16 または 0.18）が追加で必要です。`libaribtlv` と `libaribcaption` が利用可能な場合、ARIB 字幕表示が有効になります。

```sh
# ヘッドレス UI プレビュー（macOS / Linux 対応、Wayland 不要）
nix-shell --run 'make preview'

# 汎用 Linux 向け Wayland コンポジタ + OSD ビルド
make generic

# デスクトップ環境上でのネスト開発起動（Wayland / X11）
make nested

# XCode6 / Sharp 4S-C00AS1 プラットフォーム向けビルド
make board
sudo make install
```

設定ファイルは `/etc/augma/config.json`（または `$AUGMA_CONFIG` / `~/.config/augma/config.json`）から読み込まれます。詳細は [`config/config.example.json`](config/config.example.json)、[`profiles/`](profiles/)、[`keymaps/`](keymaps/) を参照してください。フォントは別途配布されます。

## 技術ドキュメント

- [アーキテクチャ解説 (英語)](docs/ARCHITECTURE.md) — 2 プロセス構成、コンポジタ、OSD コア、ARIB 字幕パイプライン、バックエンド・プラットフォーム登録機構の詳細。
- [動作モード・ビルドガイド (英語)](docs/RUNNING_MODES.md) — ヘッドレスプレビュー、ネスト開発、汎用 Linux systemd 運用、XCode6 実機モードの解説。

## ライセンス

Augma は MIT ライセンスの下で公開されています。サードパーティ製コンポーネントは各々のライセンスに従います（[`debian/copyright`](debian/copyright) を参照）。
