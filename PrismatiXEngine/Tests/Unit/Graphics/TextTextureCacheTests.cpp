#include "Engine/Graphics/TextTextureCache.h"
#include "Tests/TestSupport/TestHarness.h"

#include <string>
#include <vector>

namespace {

using px::graphics::TextCacheKey;
using px::graphics::TextTextureCache;

struct Fake {
    int id = 0;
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

    return suite.Finish();
}
