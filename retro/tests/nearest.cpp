#include "nearest.hpp"
#include <cassert>

struct Handle {
    unsigned handle;
};

int main()
{
    using namespace nearest;
    constexpr Variants<Handle> complete{{11}, {12}, {13}};
    constexpr Variants<Handle> generic{{11}, {}, {}};
    constexpr Variants<Handle> offline{{11}, {}, {13}};
    assert(complete.select(mode(false, false)).handle == 0);
    assert(complete.select(mode(true, false)).handle == 11);
    assert(complete.select(mode(false, true)).handle == 12);
    assert(complete.select(mode(true, true)).handle == 13);
    assert(generic.select(mode(false, true)).handle == 0);
    assert(generic.select(mode(true, true)).handle == 11);
    assert(offline.select(mode(false, true)).handle == 0);
    assert(offline.select(mode(true, true)).handle == 13);

    constexpr Read layers[] = {{"sample A", "rgb A\n", "%px.a\n"}, {"sample B", "rgb B\n", "%px.b\n"}};
    const std::string original = "sample A  ; data\nrgb A\nalpha A\nsample B\nrgb B\nnormal\nattributes #0 = {}\n";
    const auto changed = patch(original, layers);
    assert(changed && changed->starts_with("sample A  ; data\n%px.a\nalpha A\nsample B\n%px.b\nnormal\n"));
    assert(changed->find("declare i32 @dx.op.binary.i32(") != std::string::npos);
    assert(changed->find("declare %dx.types.ResRet.f32 @dx.op.textureLoad.f32(") != std::string::npos);
    assert(!patch(*changed, layers));
    assert(!patch(original, {}));
    assert(!patch(original.substr(0, original.find("attributes")), layers));
    assert(!patch("sample A\nrgb A\nattributes #0 = {}\n", layers));
    assert(!patch("sample A\nrgb A\nsample B\nalpha B\nattributes #0 = {}\n", layers));
}
