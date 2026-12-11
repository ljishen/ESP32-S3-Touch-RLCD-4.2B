#include <string>

#include "core/hls.h"
#include "test.h"

using core::hls::Playlist;

TEST(hls_media_playlist) {
    // As the CNR servers send it.
    const char* text =
        "#EXTM3U\r\n#EXT-X-VERSION:3\r\n#EXT-X-MEDIA-SEQUENCE:290442\r\n#EXT-X-TARGETDURATION:10\r\n"
        "#EXTINF:10.005,\r\n290442.ts\r\n#EXTINF:10.005,\r\n290443.ts?k=1\r\n\r\n";
    Playlist list;
    CHECK(core::hls::parse(text, "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8", list));
    CHECK(list.variant.empty());
    CHECK_EQ(list.firstSequence, int64_t(290442));
    CHECK_EQ(list.targetMs, uint32_t(10000));
    CHECK_EQ(list.segments.size(), size_t(2));
    CHECK_EQ(list.segments[0], std::string("http://ngcdn001.cnr.cn/live/zgzs/290442.ts"));
    CHECK_EQ(list.segments[1], std::string("http://ngcdn001.cnr.cn/live/zgzs/290443.ts?k=1"));
}

TEST(hls_master_playlist_takes_first_variant) {
    const char* text =
        "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64150,CODECS=\"mp4a.40.29\"\nchunklist_w1.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=128000\nchunklist_w2.m3u8\n";
    Playlist list;
    CHECK(core::hls::parse(text, "https://stream.example.com/live/yinyue/playlist.m3u8?t=9", list));
    CHECK_EQ(list.variant, std::string("https://stream.example.com/live/yinyue/chunklist_w1.m3u8"));
    CHECK(list.segments.empty());
}

TEST(hls_rejects_what_cannot_play) {
    Playlist list;
    CHECK(!core::hls::parse("<html>403</html>", "http://a/b.m3u8", list));
    CHECK(!core::hls::parse("#EXTM3U\n#EXT-X-TARGETDURATION:10\n", "http://a/b.m3u8", list));
    CHECK(!core::hls::parse("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n#EXTINF:10,\n1.ts\n", "http://a/b.m3u8", list));
    CHECK(core::hls::parse("#EXTM3U\n#EXT-X-KEY:METHOD=NONE\n#EXTINF:10,\n1.ts\n", "http://a/b.m3u8", list));
    CHECK(core::hls::parse("\xEF\xBB\xBF#EXTM3U\n1.ts\n", "http://a/b.m3u8", list));
}

TEST(hls_resolve) {
    using core::hls::resolve;
    const std::string base = "http://h.cn:80/live/a/index.m3u8?x=1";
    CHECK_EQ(resolve(base, "1.ts"), std::string("http://h.cn:80/live/a/1.ts"));
    CHECK_EQ(resolve(base, "/seg/1.ts"), std::string("http://h.cn:80/seg/1.ts"));
    CHECK_EQ(resolve(base, "//cdn.cn/1.ts"), std::string("http://cdn.cn/1.ts"));
    CHECK_EQ(resolve(base, "https://o.cn/1.ts"), std::string("https://o.cn/1.ts"));
    CHECK_EQ(resolve(base, "?y=2"), std::string("http://h.cn:80/live/a/index.m3u8?y=2"));
    CHECK_EQ(resolve("http://h.cn", "1.ts"), std::string("http://h.cn/1.ts"));
    CHECK_EQ(resolve("http://h.cn/", "1.ts"), std::string("http://h.cn/1.ts"));
}

TEST(hls_is_playlist) {
    CHECK(core::hls::isPlaylist("http://sk.cri.cn/hyhq.m3u8"));
    CHECK(core::hls::isPlaylist("http://a/b/INDEX.M3U8?token=1"));
    CHECK(!core::hls::isPlaylist("http://hot.asiafm.net:8000/asiafm"));
    CHECK(!core::hls::isPlaylist("http://a/b.mp3?f=.m3u8"));
}
