#include "Engine/Graphics/TextTextureCache.h"
#include "Tests/TestSupport/TestHarness.h"

#include <string>
#include <utility>
#include <vector>

namespace {

using px::graphics::TextCacheKey;
using px::graphics::TextTextureCache;

struct Fake {
    int id = 0;
};

// A value that counts how many cached values are alive, and a hash that
// notes being asked about a key once none is: the keys view strings in the
// entries that hold these values, so such a hash reads freed memory.
int g_liveValues = 0;
bool g_hashedDeadKey = false;

struct Tracked {
    bool live = false;
    Tracked() = default;
    explicit Tracked(bool) : live(true) { ++g_liveValues; }
    Tracked(Tracked&& other) noexcept : live(std::exchange(other.live, false)) {}
    Tracked& operator=(Tracked&& other) noexcept {
        if (this != &other) {
            if (live) --g_liveValues;
            live = std::exchange(other.live, false);
        }
        return *this;
    }
    ~Tracked() { if (live) --g_liveValues; }
};

struct CheckingHash {
    std::size_t operator()(const TextCacheKey& key) const noexcept {
        if (g_liveValues == 0) g_hashedDeadKey = true;
        return std::hash<int>{}(key.size);
    }
};

TextCacheKey Key(const std::string& text, const int size = 24) {
    return TextCacheKey{.text = text, .font = "Fonts/Test.ttf", .size = size};
}

}  // namespace

int main() {
    px::test::Suite suite("TextTextureCache");

    suite.Run("lookups compare the text, font and style, not the key's storage", [&] {
        std::vector<int> destroyed;
        TextTextureCache<Fake> cache(1000, [&](Fake& value) { destroyed.push_back(value.id); });
        const std::string text = "Start";
        (void)cache.Insert(Key(text), Fake{1}, 100, 1);
        const std::string copy = std::string("Sta") + "rt";
        suite.Expect(cache.Find(Key(copy), 1) && cache.Find(Key(copy), 1)->id == 1,
                     "an equal key from other strings finds the entry");
        suite.Expect(cache.Find(Key(copy, 25), 1) == nullptr, "another size is another entry");
        TextCacheKey colored = Key(copy);
        colored.color = 0xff0000ffu;
        suite.Expect(cache.Find(colored, 1) == nullptr, "another colour is another entry");
        (void)cache.Insert(Key(copy), Fake{2}, 100, 2);
        suite.Expect(cache.Size() == 1 && cache.Bytes() == 100 && destroyed == std::vector<int>{1},
                     "inserting the same key replaces and destroys the old value");
    });

    suite.Run("evicts least recently drawn first, by bytes", [&] {
        std::vector<int> destroyed;
        TextTextureCache<Fake> cache(300, [&](Fake& value) { destroyed.push_back(value.id); });
        (void)cache.Insert(Key("title"), Fake{1}, 100, 1);
        (void)cache.Insert(Key("menu"), Fake{2}, 100, 1);
        (void)cache.Insert(Key("line 1"), Fake{3}, 100, 2);
        // The static title is drawn every frame; the menu was not.
        (void)cache.Find(Key("title"), 3);
        (void)cache.Insert(Key("line 2"), Fake{4}, 100, 3);
        suite.Expect(destroyed == std::vector<int>{2}, "the least recently drawn entry goes first");
        suite.Expect(cache.Find(Key("title"), 3) != nullptr, "text drawn every frame stays resident");
        suite.Expect(cache.Bytes() == 300 && cache.Size() == 3 && cache.Evictions() == 1,
                     "the budget holds");
    });

    suite.Run("never evicts text drawn in the current frame", [&] {
        std::vector<int> destroyed;
        TextTextureCache<Fake> cache(150, [&](Fake& value) { destroyed.push_back(value.id); });
        Fake* first = cache.Insert(Key("a"), Fake{1}, 100, 7);
        Fake* second = cache.Insert(Key("b"), Fake{2}, 100, 7);
        suite.Expect(destroyed.empty() && cache.Bytes() == 200,
                     "a frame drawing more than the budget keeps all of it");
        suite.Expect(first->id == 1 && second->id == 2, "values stay valid within the frame");
        (void)cache.Insert(Key("c"), Fake{3}, 100, 8);
        suite.Expect(destroyed == std::vector<int>{1, 2} && cache.Bytes() == 100,
                     "the next frame trims back to the budget");
    });

    suite.Run("a smaller budget trims at once; clear destroys everything", [&] {
        std::vector<int> destroyed;
        TextTextureCache<Fake> cache(1000, [&](Fake& value) { destroyed.push_back(value.id); });
        for (int index = 0; index < 5; ++index)
            (void)cache.Insert(Key("label " + std::to_string(index)), Fake{index}, 100, 1);
        cache.SetBudget(250, 2);
        suite.Expect(cache.Size() == 2 && destroyed == std::vector<int>{0, 1, 2},
                     "the oldest entries go when the budget shrinks");
        cache.Clear();
        suite.Expect(cache.Size() == 0 && cache.Bytes() == 0 && destroyed.size() == 5,
                     "clear destroys every value");
    });

    // Switching language clears the cache. A sparse index (many entries
    // trimmed to a few) is cleared key by key, hashing each key again; that
    // must happen while the entries whose strings the keys view still exist
    // (the Player crashed with heap corruption on a language switch).
    suite.Run("clearing a sparse cache never reads the keys of freed entries", [&] {
        g_hashedDeadKey = false;
        {
            TextTextureCache<Tracked, CheckingHash> cache(1u << 30, {});
            for (int index = 0; index < 200; ++index)
                (void)cache.Insert(TextCacheKey{.text = "a label long enough to live on the heap",
                                                .font = "Fonts/Test.ttf", .size = index},
                                   Tracked(true), 100, 1);
            cache.SetBudget(200, 2);
            suite.Expect(cache.Size() == 2 && g_liveValues == 2, "the budget trims to two entries");
            cache.Clear();
            suite.Expect(cache.Size() == 0 && g_liveValues == 0, "clear releases every value");
            for (int index = 0; index < 200; ++index)
                (void)cache.Insert(TextCacheKey{.text = "a label long enough to live on the heap",
                                                .font = "Fonts/Test.ttf", .size = index},
                                   Tracked(true), 100, 3);
            cache.SetBudget(200, 4);
        }
        suite.Expect(g_liveValues == 0, "destroying the cache releases every value");
        suite.Expect(!g_hashedDeadKey, "no key is hashed after the entries holding its strings are gone");
    });

    return suite.Finish();
}
