#include "backend/tv/tv.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *type;
    const char *channel;
    uint16_t network_id;
    uint16_t service_id;
    uint16_t number;
    uint8_t remote_key;
    uint8_t service_type;
    AugmaStreamFormat fmt;
    const char *name;
    const char *now_title;
    const char *now_syn;
    const char *next_title;
    const char *next_syn;
    const char *later_title;
} MockSeed;

static const MockSeed MOCK_SEEDS[] = {
    /* BS4K */
    { "BS4K", "BS17_0", 11, 101, 101, 1, 0xAD, AUGMA_FMT_TLV, "NHK BSプレミアム4K",
      "世界自然遺産 4K紀行「知床・厳冬の流氷と生命」",
      "オホーツク海に押し寄せる壮大な流氷と、厳しい冬を生き抜く野生動物たちの姿を4K/HLG高精細映像で追う特別ドキュメンタリー。撮影期間120日におよぶ完全密着。",
      "BS4K ニュース・気象情報 21:00",
      "国内外の最新ニュースと全国の気象情報を4Kスタジオから生放送でお伝えします。",
      "ザ・プレミアム 4K クラシック音楽館「ウィーン・フィル特別演奏会」" },
    { "BS4K", "BS13_0", 11, 141, 141, 4, 0xAD, AUGMA_FMT_TLV, "BS日テレ 4K",
      "ぶらぶら美術・博物館 4Kスペシャル「京都・国宝の美」",
      "京都の非公開寺院を訪ね、襖絵や仏像の繊細な筆致を4Kカメラでじっくり鑑賞します。",
      "深層NEWS 4Kライブ",
      "政治・経済・国際情勢のいまを専門家と徹底議論する報道番組。",
      "4K映画劇場「夜の東京・ネオンの記憶」" },
    { "BS4K", "BS01_0", 11, 151, 151, 5, 0xAD, AUGMA_FMT_TLV, "BS朝日 4K",
      "新・鉄道絶景の旅 4K「北アルプス縦断・紅葉のトロッコ」",
      "黒部峡谷から立山連峰へと続く絶景路線を、臨場感あふれる4K映像と立体音響で巡ります。",
      "ワールドプロレスリング 4Kリターンズ",
      "注目のタイトルマッチをノーカット高画質でお届け。",
      "町山智浩のアメリカの今を知るTV" },
    { "BS4K", "BS01_1", 11, 161, 161, 6, 0xAD, AUGMA_FMT_TLV, "BS-TBS 4K",
      "美しい日本に出会う旅 4K「金沢・加賀百万石の匠」",
      "金箔工芸と九谷焼の工房を訪ね、伝統を受け継ぐ若手職人の技と日常に迫ります。",
      "報道1930 4Kセレクション",
      "一日の重要ニュースをスタジオから深掘り解説。",
      "吉田類の酒場放浪記 4K" },
    { "BS4K", "BS07_0", 11, 171, 171, 7, 0xAD, AUGMA_FMT_TLV, "BSテレ東 4K",
      "WBS ワールドビジネスサテライト 4K特番",
      "次世代半導体とエッジAIが変える日本のものづくり最前線を徹底取材します。",
      "日経ニュース プラス9",
      "マーケット動向から企業戦略まで最新経済ニュースをわかりやすく解説。",
      "孤高のグルメ 4Kリマスター版" },
    { "BS4K", "BS07_1", 11, 181, 181, 8, 0xAD, AUGMA_FMT_TLV, "BSフジ 4K",
      "プライムニュース 4K「デジタル放送と次世代映像技術」",
      "放送と通信の融合、HDR10/HLG映像標準、家庭の視聴環境の未来を識者が討論します。",
      "4K紀行「ヨーロッパ古城と街道をゆく」",
      "中世の面影を残すドイツ・ロマンチック街道の城下町を巡る旅。",
      "夜の4K夜景クルーズ・東京湾" },
    { "BS4K", "BS15_0", 11, 211, 211, 11, 0xAD, AUGMA_FMT_TLV, "BS11 4K",
      "Sword Art Online: Ordinal Scale 4K HDR Special [BS4K]",
      "2026年、AR型情報端末《オーグマー》が普及した東京で繰り広げられる次世代ビジュアル特集。4K 60fps / BT.2020 HLGマスター映像と制作陣インタビューを完全放送！",
      "ANIME+ 4K セレクション「星屑のフロンティア #09」",
      "軌道エレベーター都市《アーク》を舞台に描くSFアニメーション最新話。HDR対応で宇宙空間の繊細な光と影を再現。",
      "BS11 4K ドキュメント「日本のクラフトオーディオ工房」" },

    /* BS (2K) */
    { "BS", "BS15_0", 4, 101, 101, 1, 0x01, AUGMA_FMT_TS, "NHK BS",
      "ワイルドライフ「アラスカ・オーロラと白夜の森」",
      "北極圏の四季を長期取材。極寒の森に暮らす動物たちの生態に迫ります。",
      "国際報道2026",
      "世界各地の最新トピックを現地特派員のリポートでお伝えします。",
      "プレミアムシネマ名作選" },
    { "BS", "BS13_0", 4, 141, 141, 4, 0x01, AUGMA_FMT_TS, "BS日テレ",
      "おぎやはぎの愛車遍歴 NO CAR, NO LIFE!",
      "ゲストの人生を彩った歴代の名車とともに思い出を振り返るトーク番組。",
      "深層NEWS",
      "最新ニュースを多角的に掘り下げる報道番組。",
      "ボウリング革命 P★League" },
    { "BS", "BS01_0", 4, 151, 151, 5, 0x01, AUGMA_FMT_TS, "BS朝日",
      "ウチ、\"断捨離\"しました！",
      "片づけに悩む家族のもとを訪れ、暮らしと心を整えるドキュメンタリー。",
      "ケンコバのほろ酔いビジホ泊",
      "全国ビジネスホテルと地元グルメを巡る気ままな一人旅。",
      "ベストヒットUSA" },
    { "BS", "BS01_1", 4, 161, 161, 6, 0x01, AUGMA_FMT_TS, "BS-TBS",
      "町中華で飲ろうぜ",
      "昭和の面影を残す街角の中華料理店で絶品メニューを味わいます。",
      "報道1930",
      "ニュースの現場から独自視点で解説する報道番組。",
      "X年後の関係者たち" },
    { "BS", "BS03_1", 4, 171, 171, 7, 0x01, AUGMA_FMT_TS, "BSテレ東",
      "開運！なんでも鑑定団 傑作選",
      "全国各地から寄せられたお宝の真贋と驚きの鑑定額に迫ります。",
      "日経ニュース プラス9",
      "経済の今をわかりやすく解説するニュース番組。",
      "ワカコ酒 セレクション" },
    { "BS", "BS13_1", 4, 181, 181, 8, 0x01, AUGMA_FMT_TS, "BSフジ",
      "BSフジLIVE プライムニュース",
      "テーマを一つに絞り込み、2時間じっくり議論する生放送報道番組。",
      "クイズ！脳ベルSHOW",
      "懐かしの問題で脳を活性化させるバラエティクイズ。",
      "鉄道伝説" },
    { "BS", "BS09_0", 4, 211, 211, 11, 0x01, AUGMA_FMT_TS, "BS11 イレブン",
      "報道ライブ インサイドOUT",
      "政治・経済・外交のキーパーソンをスタジオに招き本音に迫ります。",
      "ANIME+ ナイトシアター",
      "話題の最新アニメ作品を連続放送。",
      "MOTORISE" },
    { "BS", "BS09_2", 4, 222, 222, 12, 0x01, AUGMA_FMT_TS, "BS12 トゥエルビ",
      "ハワイに恋して！",
      "オアフ島とネイバーアイランドの最新スポットを紹介。",
      "土曜洋画劇場 セレクション",
      "名作アクション映画をノーカットでお届け。",
      "昭和歌謡ベストテン" },

    /* GR (地デジ) */
    { "GR", "27", 32736, 1024, 11, 1, 0x01, AUGMA_FMT_TS, "NHK総合",
      "NHKニュース7〜首都圏ネットワーク特集",
      "きょうの国内外の主要ニュースと気象情報を詳しくお伝えします。",
      "クローズアップ現代",
      "いま社会で起きている変化の最前線を多角的に取材。",
      "ニュースウオッチ9" },
    { "GR", "26", 32737, 1032, 21, 2, 0x01, AUGMA_FMT_TS, "NHK Eテレ",
      "サイエンスZERO「量子コンピュータと光通信」",
      "最先端の科学技術を実験とスタジオ解説でわかりやすく紐解きます。",
      "きょうの料理",
      "季節の食材を活かした家庭料理のコツを紹介。",
      "クラシックTV" },
    { "GR", "25", 32738, 1040, 41, 4, 0x01, AUGMA_FMT_TS, "日テレ",
      "有吉の壁 2時間スペシャル",
      "人気芸人たちが商店街を舞台に爆笑ネタを披露。",
      "news zero",
      "一日のニュースをわかりやすく伝える報道番組。",
      "上田と女が吠える夜" },
    { "GR", "24", 32741, 1064, 51, 5, 0x01, AUGMA_FMT_TS, "テレビ朝日",
      "報道ステーション 特別編",
      "国内外の最新ニュースとスポーツ速報をお届けします。",
      "アメトーーク！",
      "共通の趣味やテーマで熱く語り合うトークバラエティ。",
      "タモリ倶楽部 セレクション" },
    { "GR", "22", 32739, 1048, 61, 6, 0x01, AUGMA_FMT_TS, "TBS",
      "マツコの知らない世界",
      "特定のジャンルを極めたゲストが熱いプレゼンを繰り広げます。",
      "news23",
      "きょうのニュースを現場取材とスタジオ解説でお伝えします。",
      "水曜日のダウンタウン" },
    { "GR", "23", 32742, 1072, 71, 7, 0x01, AUGMA_FMT_TS, "テレビ東京",
      "家、ついて行ってイイですか？",
      "終電を逃した方のご自宅を訪ね、人生ドラマを伺うドキュメント。",
      "WBS ワールドビジネスサテライト",
      "最新の経済ニュースと注目トレンドをお届けします。",
      "モヤモヤさまぁ〜ず2" },
    { "GR", "21", 32740, 1056, 81, 8, 0x01, AUGMA_FMT_TS, "フジテレビ",
      "ホンマでっか！？TV",
      "各分野の評論家軍団が最新研究と意外な豆知識を披露。",
      "FNN Live News α",
      "働く世代に向けた最新ニュースとビジネス情報。",
      "全力！脱力タイムズ" },
    { "GR", "16", 32391, 23608, 91, 9, 0x01, AUGMA_FMT_TS, "TOKYO MX",
      "堀潤 Live Junction",
      "東京のローカルニュースと多彩なコメンテーターによる議論。",
      "MXアニメ枠「アインクラッド戦記」",
      "人気ファンタジーアニメの再放送。",
      "5時に夢中！ダイジェスト" },
};

size_t augma_mock_seed_count(void) {
    return sizeof(MOCK_SEEDS) / sizeof(MOCK_SEEDS[0]);
}

void augma_mock_build_data(int64_t anchor_ms,
                           AugmaService *services, size_t max_services, size_t *out_n_services,
                           AugmaProgram *programs, size_t max_programs, size_t *out_n_programs) {
    /* Align base slot to the top of the anchor hour (e.g. 20:00:00 for 20:36:00 => 60% elapsed!) */
    int64_t hour_ms = 3600LL * 1000LL;
    int64_t slot_start = (anchor_ms / hour_ms) * hour_ms;

    size_t ns = 0, np = 0;
    size_t count = augma_mock_seed_count();
    for (size_t i = 0; i < count && ns < max_services; i++) {
        const MockSeed *sd = &MOCK_SEEDS[i];
        AugmaService *s = &services[ns++];
        memset(s, 0, sizeof(*s));
        s->id = (uint64_t)sd->network_id * 100000ULL + (uint64_t)sd->service_id;
        s->network_id = sd->network_id;
        s->service_id = sd->service_id;
        s->stream_id = (sd->fmt == AUGMA_FMT_TLV) ? (uint32_t)(0x4000 + i) : 0;
        augma_strlcpy(s->type, sd->type, sizeof(s->type));
        augma_strlcpy(s->channel, sd->channel, sizeof(s->channel));
        augma_strlcpy(s->name, sd->name, sizeof(s->name));
        s->number = sd->number;
        s->remote_key = sd->remote_key;
        s->service_type = sd->service_type;
        s->native_format = sd->fmt;
        s->has_logo = false;

        /* 3 EPG slots per service: NOW (60 min, 20:00..21:00 -> 60% at 20:36), NEXT (60 min), LATER (60 min) */
        int64_t start0 = slot_start;
        int32_t dur0 = (int32_t)hour_ms;
        if (sd->service_id != 211 || strcmp(sd->type, "BS4K") != 0) {
            /* Slightly stagger other channels so drawer progress bars look varied & authentic */
            int64_t off_min = (int64_t)((i * 10) % 30);
            start0 = slot_start - off_min * 60000LL;
            dur0 = (int32_t)((60 + (i % 3) * 15) * 60000LL);
        }

        if (np + 3 <= max_programs) {
            AugmaProgram *p0 = &programs[np++];
            memset(p0, 0, sizeof(*p0));
            p0->id = s->id * 100ULL + 1;
            p0->service = s->id;
            p0->event_id = 1001 + (uint32_t)i;
            p0->start_ms = start0;
            p0->duration_ms = dur0;
            augma_strlcpy(p0->title, sd->now_title, sizeof(p0->title));
            augma_strlcpy(p0->synopsis, sd->now_syn, sizeof(p0->synopsis));
            augma_strlcpy(p0->video, sd->fmt == AUGMA_FMT_TLV ? "2160p HEVC" : "1080i MPEG2", sizeof(p0->video));
            augma_strlcpy(p0->transfer, sd->fmt == AUGMA_FMT_TLV ? "bt2100-hlg" : "bt709", sizeof(p0->transfer));
            p0->is_free = true;

            AugmaProgram *p1 = &programs[np++];
            memset(p1, 0, sizeof(*p1));
            p1->id = s->id * 100ULL + 2;
            p1->service = s->id;
            p1->event_id = 2001 + (uint32_t)i;
            p1->start_ms = start0 + dur0;
            p1->duration_ms = 3600000;
            augma_strlcpy(p1->title, sd->next_title, sizeof(p1->title));
            augma_strlcpy(p1->synopsis, sd->next_syn, sizeof(p1->synopsis));
            augma_strlcpy(p1->video, p0->video, sizeof(p1->video));
            augma_strlcpy(p1->transfer, p0->transfer, sizeof(p1->transfer));
            p1->is_free = true;

            AugmaProgram *p2 = &programs[np++];
            memset(p2, 0, sizeof(*p2));
            p2->id = s->id * 100ULL + 3;
            p2->service = s->id;
            p2->event_id = 3001 + (uint32_t)i;
            p2->start_ms = start0 + dur0 + 3600000;
            p2->duration_ms = 3600000;
            augma_strlcpy(p2->title, sd->later_title, sizeof(p2->title));
            augma_strlcpy(p2->synopsis, "次期放送枠の番組情報です。", sizeof(p2->synopsis));
            augma_strlcpy(p2->video, p0->video, sizeof(p2->video));
            augma_strlcpy(p2->transfer, p0->transfer, sizeof(p2->transfer));
            p2->is_free = true;
        }
    }

    if (out_n_services) *out_n_services = ns;
    if (out_n_programs) *out_n_programs = np;
}
