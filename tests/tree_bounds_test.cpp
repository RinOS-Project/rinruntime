/* SPDX-License-Identifier: MIT */
/*
 * Tree widget bounds: the depth limit and the item limit reject additions
 * atomically, and the hierarchy stays consistent at both limits.
 */
#include <rinruntime/widgets.hpp>

using RinRuntime::Tree;
using RinRuntime::TreeItem;

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

/* Count items and maximum depth through the public roots() view. */
void measure(const std::vector<TreeItem>& values, std::size_t depth,
             std::size_t& count, std::size_t& maxDepth) {
    for (const auto& value : values) {
        ++count;
        if (depth > maxDepth) maxDepth = depth;
        measure(value.children, depth + 1u, count, maxDepth);
    }
}

constexpr std::size_t kMaxDepth = 64u;
constexpr std::size_t kMaxItems = 4096u;

void testDepthLimit() {
    Tree tree;
    uint64_t parent = tree.addRoot("level 1");
    assert(parent != 0u);
    /* Build a chain of kMaxDepth levels; each addChild succeeds. */
    for (std::size_t level = 2u; level <= kMaxDepth; ++level) {
        const uint64_t child = tree.addChild(parent, "level");
        assert(child != 0u);
        parent = child;
    }
    std::size_t count = 0u;
    std::size_t maxDepth = 0u;
    measure(tree.roots(), 1u, count, maxDepth);
    assert(count == kMaxDepth);
    assert(maxDepth == kMaxDepth);

    /* One level deeper is refused and leaves the tree unchanged. */
    assert(tree.addChild(parent, "too deep") == 0u);
    count = 0u;
    maxDepth = 0u;
    measure(tree.roots(), 1u, count, maxDepth);
    assert(count == kMaxDepth);
    assert(maxDepth == kMaxDepth);

    /* The deepest item can still be selected and expanded or collapsed. */
    assert(tree.selectedItemId() == 0u);
    assert(tree.setExpanded(parent, true) == false);  /* no children */
}

void testItemLimit() {
    Tree tree;
    uint64_t lastRoot = 0u;
    for (std::size_t index = 0u; index < kMaxItems; ++index) {
        lastRoot = tree.addRoot("item");
        assert(lastRoot != 0u);
    }
    /* At the limit, both kinds of addition are rejected atomically. */
    assert(tree.addRoot("overflow") == 0u);
    assert(tree.addChild(lastRoot, "overflow") == 0u);
    std::size_t count = 0u;
    std::size_t maxDepth = 0u;
    measure(tree.roots(), 1u, count, maxDepth);
    assert(count == kMaxItems);
    assert(maxDepth == 1u);
}

void testRejectedAdditionsLeaveIdsUsable() {
    Tree tree;
    const uint64_t first = tree.addRoot("first");
    assert(first != 0u);
    assert(tree.addChild(0u, "missing parent") == 0u);
    assert(tree.addRoot(std::string(4097u, 'x')) == 0u);
    const uint64_t second = tree.addRoot("second");
    assert(second == first + 1u);
    assert(tree.setExpanded(first, true) == false);
    const uint64_t child = tree.addChild(first, "child");
    assert(child == second + 1u);
    assert(tree.setExpanded(first, true) == true);
    assert(tree.setExpanded(first, true) == false);
}

}  // namespace

int main() {
    testDepthLimit();
    testItemLimit();
    testRejectedAdditionsLeaveIdsUsable();
    return 0;
}
