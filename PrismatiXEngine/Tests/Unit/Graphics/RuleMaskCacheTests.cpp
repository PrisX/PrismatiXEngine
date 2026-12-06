// The masks whole-screen rule wipes reuse: keyed by rule, screen size and
// direction, the most recent first, bounded by entries and bytes.
#include "Engine/Graphics/RuleMaskCache.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cstddef>
#include <memory>
#include <string>

namespace {

using px::graphics::RuleMask;
using px::graphics::RuleMaskCache;
using px::graphics::RuleMaskKey;

std::shared_ptr<const RuleMask> Mask(const int width, const int height) {
    auto mask = std::make_shared<RuleMask>();
    mask->width = width;
    mask->height = height;
    mask->values.assign(static_cast<std::size_t>(width) * height, 0);
    mask->rowMin.assign(static_cast<std::size_t>(height), 0);
    mask->rowMax.assign(static_cast<std::size_t>(height), 255);
    return mask;
}

RuleMaskKey Key(const std::string& path, const int width = 64, const int height = 36,
                const bool reverse = false) {
    return {path, width, height, reverse};
}

}  // namespace

int main() {
    px::test::Suite suite("RuleMaskCache");

    suite.Run("a mask is found by rule, size and direction", [&] {
        RuleMaskCache cache;
        const auto mask = Mask(64, 36);
        cache.Insert(Key("Rules/clouds.png"), mask);
        suite.Expect(cache.Find(Key("Rules/clouds.png")) == mask, "the same rule finds its mask");
        suite.Expect(!cache.Find(Key("Rules/clouds.png", 128, 72)), "another screen size is another mask");
        suite.Expect(!cache.Find(Key("Rules/clouds.png", 64, 36, true)), "a reverse wipe is another mask");
        suite.Expect(!cache.Find(Key("Rules/stripes.png")), "another rule is another mask");
    });

    suite.Run("the least recently used mask goes first", [&] {
        RuleMaskCache cache;
        for (std::size_t index = 0; index < RuleMaskCache::kMaxEntries; ++index)
            cache.Insert(Key("Rules/" + std::to_string(index) + ".png"), Mask(64, 36));
        suite.Expect(cache.Find(Key("Rules/0.png")) != nullptr, "the oldest is used again");
        cache.Insert(Key("Rules/new.png"), Mask(64, 36));
        suite.Expect(cache.Size() == RuleMaskCache::kMaxEntries, "the cache keeps its bound");
        suite.Expect(cache.Find(Key("Rules/0.png")) != nullptr, "the mask used again stays");
        suite.Expect(!cache.Find(Key("Rules/1.png")), "the least recently used one is evicted");
    });

    suite.Run("inserting a key again replaces its mask", [&] {
        RuleMaskCache cache;
        cache.Insert(Key("Rules/clouds.png"), Mask(64, 36));
        const auto replacement = Mask(64, 36);
        cache.Insert(Key("Rules/clouds.png"), replacement);
        suite.Expect(cache.Size() == 1 && cache.Find(Key("Rules/clouds.png")) == replacement,
                     "one entry, the new mask");
    });

    suite.Run("the cache is bounded by bytes and never frees a mask in use", [&] {
        RuleMaskCache cache;
        // 3840x2160: about 8 MiB each.
        const auto first = Mask(3840, 2160);
        cache.Insert(Key("Rules/a.png", 3840, 2160), first);
        for (const char* path : {"Rules/b.png", "Rules/c.png", "Rules/d.png", "Rules/e.png", "Rules/f.png"})
            cache.Insert(Key(path, 3840, 2160), Mask(3840, 2160));
        suite.Expect(cache.Bytes() <= RuleMaskCache::kMaxBytes &&
                         cache.Size() <= RuleMaskCache::kMaxEntries,
                     "entries and bytes stay within their bounds");
        suite.Expect(!cache.Find(Key("Rules/a.png", 3840, 2160)) && first->values.size() == 3840u * 2160u,
                     "an evicted mask still held by a transition stays intact");
        cache.Insert(Key("Rules/huge.png", 8192, 8192), Mask(8192, 8192));
        suite.Expect(!cache.Find(Key("Rules/huge.png", 8192, 8192)), "a mask over the byte bound is not kept");
        cache.Clear();
        suite.Expect(cache.Size() == 0 && cache.Bytes() == 0, "clearing empties it");
    });

    return suite.Finish();
}
