#include "region/SelectionMask.h"
#include <cstdlib>
#include <iostream>
using namespace komapaint::region;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)
int main()
{
    SelectionMask mask(-300, -200, 800, 600);
    CHECK(mask.left() == -300 && mask.top() == -200);
    CHECK(mask.right() == 500 && mask.bottom() == 400);
    CHECK(mask.at(-301, 0) == 0);
    CHECK(mask.at(0, 0) == 0);
    CHECK(!mask.hasSelection());

    mask.setPixel(-300, -200, 255);
    mask.setPixel(-1, -1, 128);
    CHECK(mask.at(-300, -200) == 255);
    CHECK(mask.at(-1, -1) == 128);
    const auto b = mask.bounds();
    CHECK(b.x == -300 && b.y == -200 && b.width == 300 && b.height == 200);

    mask.applyShape(SelectionShape::Rectangle, -320.0, -220.0, -280.0, -190.0,
                    false, 0, SelectionOp::Replace);
    CHECK(mask.at(-300, -200) == 255);
    CHECK(mask.at(-281, -191) == 255);
    CHECK(mask.at(-279, -191) == 0);

    const auto snapshot = mask.snapshot();
    CHECK(snapshot.left == -300 && snapshot.top == -200);
    mask.expandTo(-512, -256, 64, 64);
    CHECK(mask.left() == -512 && mask.top() == -256);
    CHECK(mask.right() == 500 && mask.bottom() == 400);
    CHECK(mask.at(-300, -200) == 255); // growth does not move coverage
    mask.setPixel(-500, -250, 255);
    CHECK(mask.at(-500, -250) == 255);
    mask.restore(snapshot);
    CHECK(mask.left() == -300 && mask.top() == -200);
    CHECK(mask.at(-500, -250) == 0);

    mask.selectAll();
    const auto all = mask.bounds();
    CHECK(all.x == -300 && all.y == -200 && all.width == 800 && all.height == 600);
    CHECK(mask.at(-512, 0) == 0);
    mask.invert();
    CHECK(!mask.hasSelection());
    std::cout << "Selection mask tests passed\n";
}
