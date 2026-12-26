#include <doctest/doctest.h>

#include <memory>
#include <string>

#include "app/shell/cards.hpp"
#include "support/fixed_metrics.hpp"
#include "ui/animation.hpp"
#include "ui/box.hpp"
#include "ui/context.hpp"
#include "ui/focus.hpp"
#include "ui/hints.hpp"
#include "ui/list.hpp"
#include "ui/scroll.hpp"
#include <nanovg.h>
#include "render/nvg_sw.hpp"
#include "render/raster.hpp"
#include <vector>

using namespace playtube::ui;

namespace {

struct Item : View {
    int boundIndex = -1;
    Item() {
        focusable = true;
        width = SizeSpec::fill();
        height = SizeSpec::fill();
    }
};

struct Numbers : DataSource {
    int size;
    int created = 0;
    explicit Numbers(int count) : size(count) {}
    int count() const override { return size; }
    std::unique_ptr<View> create() override {
        ++created;
        return std::make_unique<Item>();
    }
    void bind(View& view, int index) override { static_cast<Item&>(view).boundIndex = index; }
};

struct Fixture {
    playtube::test::FixedMetrics metrics;
    FocusManager focus;
    Animator animator;
    Box root{Axis::Column};
    Fixture() {
        context().focus = &focus;
        context().animator = &animator;
        focus.setScope(&root);
    }
    ~Fixture() {
        root.clearChildren();
        context().focus = nullptr;
        context().animator = nullptr;
    }
    void settle() {
        for (int i = 0; i < 60; ++i) {
            animator.tick(1000.0f / 60.0f);
            root.place({0, 0, 1000, 700}, metrics);
        }
    }
    int focusedIndex() const { return static_cast<Item*>(focus.focused())->boundIndex; }
};

HList* addRow(Box& root, int count, Numbers** source = nullptr) {
    HList* row = root.add<HList>(Size{100, 150}, 10.0f);
    auto numbers = std::make_unique<Numbers>(count);
    if (source != nullptr) {
        *source = numbers.get();
    }
    row->setSource(std::move(numbers));
    return row;
}

}  // namespace

TEST_CASE("a long row only materializes a window of items") {
    Fixture f;
    Numbers* source = nullptr;
    HList* row = addRow(f.root, 1000, &source);
    f.settle();
    CHECK(row->materializedCount() <= 25);
    CHECK(row->viewAt(0) != nullptr);
    CHECK(row->viewAt(500) == nullptr);
    REQUIRE(f.focus.focus(row));
    CHECK(f.focusedIndex() == 0);
    for (int i = 0; i < 20; ++i) {
        CHECK(f.focus.move(Direction::Right));
        f.settle();
    }
    CHECK(row->focusedIndex() == 20);
    CHECK(f.focusedIndex() == 20);
    CHECK(row->scrollOffset() == doctest::Approx(20 * 110 + 100 - 1000));
    CHECK(row->materializedCount() <= 25);
    CHECK(source->created <= 30);
}

TEST_CASE("moving among items already on screen does not scroll the row") {
    Fixture f;
    HList* row = addRow(f.root, 30);
    f.settle();
    REQUIRE(f.focus.focus(row));
    // items are 100px wide with 10px spacing inside a 1000px viewport: items 0..8 all fit
    for (int i = 0; i < 4; ++i) {
        CHECK(f.focus.move(Direction::Right));
        f.settle();
    }
    CHECK(row->focusedIndex() == 4);
    CHECK(row->scrollOffset() == doctest::Approx(0));
}

TEST_CASE("the row stops at both ends and scrolls no further than its content") {
    Fixture f;
    HList* row = addRow(f.root, 4);
    f.settle();
    f.focus.focus(row);
    CHECK_FALSE(f.focus.move(Direction::Left));
    for (int i = 0; i < 3; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    CHECK_FALSE(f.focus.move(Direction::Right));
    CHECK(row->scrollOffset() == doctest::Approx(0));  // 4 items fit in 1000
}

TEST_CASE("near-end fires once per length when focus approaches the end") {
    Fixture f;
    Numbers* source = nullptr;
    HList* row = addRow(f.root, 10, &source);
    int calls = 0;
    row->onNearEnd(3, [&] { ++calls; });
    f.settle();
    f.focus.focus(row);
    for (int i = 0; i < 9; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    CHECK(calls == 1);
    source->size = 20;
    row->reload();
    f.settle();
    for (int i = 0; i < 10; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    CHECK(calls == 2);
}

TEST_CASE("shrinking the data clamps the focus onto a live item") {
    Fixture f;
    Numbers* source = nullptr;
    HList* row = addRow(f.root, 1000, &source);
    f.settle();
    f.focus.focus(row);
    for (int i = 0; i < 30; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    source->size = 10;
    row->reload();
    f.settle();
    CHECK(row->focusedIndex() == 9);
    REQUIRE(f.focus.focused() != nullptr);
    CHECK(f.focus.focused() == row->viewAt(9));
}

TEST_CASE("rows remember their item when focus comes back") {
    Fixture f;
    HList* first = addRow(f.root, 50);
    HList* second = addRow(f.root, 50);
    f.settle();
    f.focus.focus(first);
    for (int i = 0; i < 5; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    CHECK(f.focus.move(Direction::Down));
    f.settle();
    CHECK(second->focusedIndex() == 0);
    CHECK(f.focus.move(Direction::Up));
    CHECK(first->focusedIndex() == 5);
    CHECK(f.focusedIndex() == 5);
}

TEST_CASE("a grid moves by columns and rows") {
    Fixture f;
    Grid* grid = f.root.add<Grid>(Size{100, 150}, 10.0f, 5);
    grid->height = SizeSpec::fixed(500);
    grid->setSource(std::make_unique<Numbers>(98));
    f.settle();
    f.focus.focus(grid);
    f.focus.move(Direction::Right);
    f.focus.move(Direction::Right);
    CHECK(grid->focusedIndex() == 2);
    f.focus.move(Direction::Down);
    CHECK(grid->focusedIndex() == 7);
    f.focus.move(Direction::Right);
    f.focus.move(Direction::Right);
    CHECK(grid->focusedIndex() == 9);
    CHECK_FALSE(f.focus.move(Direction::Right));
    for (int i = 0; i < 30; ++i) {
        f.focus.move(Direction::Down);
        f.settle();
    }
    CHECK(grid->focusedIndex() == 97);  // last row: 95..97
    CHECK(grid->materializedCount() <= 60);
    CHECK(grid->scrollOffset() > 0);
}

TEST_CASE("a vertical scroll brings the focused row to the top") {
    Fixture f;
    VScroll* scroll = f.root.add<VScroll>();
    scroll->height = SizeSpec::fixed(500);
    scroll->width = SizeSpec::fill();
    auto column = std::make_unique<Box>(Axis::Column);
    column->gap = 20;
    std::vector<HList*> rows;
    for (int i = 0; i < 8; ++i) {
        rows.push_back(addRow(*column, 20));
    }
    scroll->setContent(std::move(column));
    f.settle();
    f.focus.focus(rows[0]);
    for (int i = 0; i < 3; ++i) {
        f.focus.move(Direction::Down);
        f.settle();
    }
    CHECK(rows[3]->focusedIndex() == 0);
    CHECK(scroll->scrollOffset() == doctest::Approx(rows[3]->frame.y));
    for (int i = 0; i < 3; ++i) {
        f.focus.move(Direction::Up);
        f.settle();
    }
    CHECK(scroll->scrollOffset() == doctest::Approx(0));
}

TEST_CASE("a row focused at the bottom of a Nearest scroll stays clear of the button hints") {
    Fixture f;
    VScroll* scroll = f.root.add<VScroll>();
    scroll->policy = VScroll::Policy::Nearest;
    scroll->height = SizeSpec::fixed(500);
    scroll->width = SizeSpec::fill();
    auto column = std::make_unique<Box>(Axis::Column);
    column->gap = 20;
    column->padding = {0, 0, 200, 0};
    std::vector<HList*> rows;
    for (int i = 0; i < 8; ++i) {
        rows.push_back(addRow(*column, 20));
    }
    scroll->setContent(std::move(column));
    f.settle();
    f.focus.focus(rows[0]);
    for (int i = 0; i < 7; ++i) {
        f.focus.move(Direction::Down);
        f.settle();
    }
    REQUIRE(rows[7]->focusedIndex() == 0);
    const float bottomOnScreen = rows[7]->frame.y + rows[7]->frame.height - scroll->scrollOffset();
    CHECK(bottomOnScreen == doctest::Approx(500 - scroll->nearestBottomMargin));
    CHECK(scroll->nearestBottomMargin > 104);  // the hints' fade
}

TEST_CASE("destroying a list while one of its items is focused clears the focus") {
    Fixture f;
    HList* row = addRow(f.root, 100);
    f.settle();
    f.focus.focus(row);
    f.focus.move(Direction::Right);
    f.root.clearChildren();
    CHECK(f.focus.focused() == nullptr);
}

TEST_CASE("the first focusable row keeps the content above it visible") {
    Fixture f;
    VScroll* scroll = f.root.add<VScroll>();
    scroll->height = SizeSpec::fixed(500);
    scroll->width = SizeSpec::fill();
    auto column = std::make_unique<Box>(Axis::Column);
    column->gap = 20;
    View* header = column->add<View>();
    header->height = SizeSpec::fixed(120);
    header->width = SizeSpec::fill();
    std::vector<HList*> rows;
    for (int i = 0; i < 6; ++i) {
        rows.push_back(addRow(*column, 20));
    }
    scroll->setContent(std::move(column));
    f.settle();
    f.focus.focus(rows[0]);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(0));
    f.focus.move(Direction::Down);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(rows[1]->frame.y));
}

TEST_CASE("rows kept in a column of their own (the home's) still come to the top when focused") {
    Fixture f;
    VScroll* scroll = f.root.add<VScroll>();
    scroll->height = SizeSpec::fixed(500);
    scroll->width = SizeSpec::fill();
    auto column = std::make_unique<Box>(Axis::Column);
    column->gap = 20;
    HList* bar = addRow(*column, 20);
    auto* rowsBox = column->add<Box>(Axis::Column);  // the rows, cleared and filled again on reload
    rowsBox->width = SizeSpec::fill();
    rowsBox->gap = 20;
    std::vector<HList*> rows;
    for (int i = 0; i < 6; ++i) {
        rows.push_back(addRow(*rowsBox, 20));
    }
    scroll->setContent(std::move(column));
    scroll->setHeader(bar);
    f.settle();
    f.focus.focus(rows[0]);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(0));
    for (int i = 0; i < 2; ++i) {
        f.focus.move(Direction::Down);
        f.settle();
    }
    CHECK(rows[2]->focusedIndex() == 0);
    CHECK(scroll->scrollOffset() == doctest::Approx(rowsBox->frame.y + rows[2]->frame.y));
}

TEST_CASE("a focusable header (the navigation bar) does not count as the first row") {
    Fixture f;
    VScroll* scroll = f.root.add<VScroll>();
    scroll->height = SizeSpec::fixed(500);
    scroll->width = SizeSpec::fill();
    auto column = std::make_unique<Box>(Axis::Column);
    column->gap = 20;
    HList* bar = addRow(*column, 20);
    std::vector<HList*> rows;
    for (int i = 0; i < 6; ++i) {
        rows.push_back(addRow(*column, 20));
    }
    scroll->setContent(std::move(column));
    scroll->setHeader(bar);
    f.settle();
    f.focus.focus(rows[0]);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(0));
    f.focus.focus(bar);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(0));
    f.focus.focus(rows[1]);
    f.settle();
    CHECK(scroll->scrollOffset() == doctest::Approx(rows[1]->frame.y));
}

namespace {

struct Other : View {
    Other() {
        focusable = true;
        width = SizeSpec::fill();
        height = SizeSpec::fill();
    }
};

struct Others : DataSource {
    int binds = 0;
    int wrongViews = 0;
    int count() const override { return 3; }
    std::unique_ptr<View> create() override { return std::make_unique<Other>(); }
    void bind(View& view, int) override {
        ++binds;
        if (dynamic_cast<Other*>(&view) == nullptr) {
            ++wrongViews;
        }
    }
};

}  // namespace

TEST_CASE("a new data source gets its own items and the focus moves to its first one") {
    Fixture f;
    HList* row = addRow(f.root, 50);
    f.settle();
    f.focus.focus(row);
    for (int i = 0; i < 5; ++i) {
        f.focus.move(Direction::Right);
        f.settle();
    }
    auto others = std::make_unique<Others>();
    Others* source = others.get();
    row->setSource(std::move(others));
    f.settle();
    CHECK(source->binds > 0);
    CHECK(source->wrongViews == 0);
    REQUIRE(f.focus.focused() != nullptr);
    CHECK(f.focus.focused() == row->viewAt(0));
}

namespace {
std::vector<int> gDrawn;
struct Recorded : View {
    int boundIndex = -1;
    Recorded() {
        focusable = true;
        width = SizeSpec::fill();
        height = SizeSpec::fill();
    }
    void draw(NVGcontext* vg) const override {
        gDrawn.push_back(boundIndex);
        View::draw(vg);
    }
};
struct RecordedSource : DataSource {
    int count() const override { return 5; }
    std::unique_ptr<View> create() override { return std::make_unique<Recorded>(); }
    void bind(View& view, int index) override { static_cast<Recorded&>(view).boundIndex = index; }
};
}  // namespace

TEST_CASE("the focused item is drawn after its neighbours (it grows over them)") {
    Fixture f;
    HList* row = f.root.add<HList>(Size{100, 150}, 10.0f);
    row->width = SizeSpec::fill();
    row->setSource(std::make_unique<RecordedSource>());
    f.settle();
    REQUIRE(f.focus.focus(row));
    REQUIRE(f.focus.move(Direction::Right));
    f.settle();
    playtube::render::Surface surface(64, 64);
    NVGcontext* vg = playtube::render::createSoftwareCanvas(surface, 1);
    gDrawn.clear();
    nvgBeginFrame(vg, 64, 64, 1);
    f.root.draw(vg);
    nvgCancelFrame(vg);
    playtube::render::destroySoftwareCanvas(vg);
    REQUIRE(gDrawn.size() >= 3);
    CHECK(gDrawn.back() == 1);
}

TEST_CASE("a scroll with a maximum height fits short content and caps long content") {
    Fixture f;
    auto* column = f.root.add<Box>(Axis::Column);
    VScroll* shortScroll = column->add<VScroll>();
    shortScroll->height = SizeSpec::fit();
    shortScroll->maxHeight = 300;
    auto shortContent = std::make_unique<View>();
    shortContent->height = SizeSpec::fixed(120);
    shortScroll->setContent(std::move(shortContent));
    VScroll* longScroll = column->add<VScroll>();
    longScroll->height = SizeSpec::fit();
    longScroll->maxHeight = 300;
    auto longContent = std::make_unique<View>();
    longContent->height = SizeSpec::fixed(900);
    longScroll->setContent(std::move(longContent));
    f.settle();
    CHECK(shortScroll->frame.height == doctest::Approx(120));
    CHECK(longScroll->frame.height == doctest::Approx(300));
}

TEST_CASE("a grid focused before it had its size scrolls back once it is laid out") {
    Fixture f;
    Grid* grid = f.root.add<Grid>(Size{100, 150}, 10.0f, 4);
    grid->setSource(std::make_unique<Numbers>(6));
    grid->visible = false;  // hidden: no size yet
    f.settle();
    grid->visible = true;
    REQUIRE(f.focus.focus(grid));  // focused before any layout gave it a height
    f.settle();
    CHECK(grid->focusedIndex() == 0);
    CHECK(grid->scrollOffset() == doctest::Approx(0));
}

namespace {

// 5 columns in 500 px: rows 160 apart, three of them whole on screen
Grid* addGrid(Box& root, int count, Numbers** source = nullptr) {
    Grid* grid = root.add<Grid>(Size{100, 150}, 10.0f, 5);
    grid->height = SizeSpec::fixed(500);
    grid->padding = Insets::all(20);
    auto numbers = std::make_unique<Numbers>(count);
    if (source != nullptr) {
        *source = numbers.get();
    }
    grid->setSource(std::move(numbers));
    return grid;
}

void press(Fixture& f, Direction direction, int times) {
    for (int i = 0; i < times; ++i) {
        f.focus.move(direction);
        f.settle();
    }
}

}  // namespace

TEST_CASE("a grid keeps its focused row at the top, going down and going up") {
    Fixture f;
    Grid* grid = addGrid(f.root, 98);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    for (int row = 1; row <= 6; ++row) {
        press(f, Direction::Down, 1);
        CHECK(grid->scrollOffset() == doctest::Approx(row * 160));
    }
    for (int row = 5; row >= 0; --row) {
        press(f, Direction::Up, 1);
        CHECK(grid->scrollOffset() == doctest::Approx(row * 160));
    }
}

TEST_CASE("a grid ends on a whole row, with the last row whole") {
    Fixture f;
    Grid* grid = addGrid(f.root, 98);  // 20 rows, 3230 px of content
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 25);
    CHECK(grid->focusedIndex() == 95);  // the last row, its first column
    CHECK(grid->scrollOffset() == doctest::Approx(18 * 160));  // 2730 is not enough, the next whole row
    REQUIRE(grid->viewAt(97) != nullptr);
    CHECK(grid->viewAt(97)->frame.bottom() - grid->scrollOffset() <= 500 - 20);
    press(f, Direction::Up, 1);
    CHECK(grid->scrollOffset() == doctest::Approx(18 * 160));
    press(f, Direction::Up, 1);
    CHECK(grid->scrollOffset() == doctest::Approx(17 * 160));
}

TEST_CASE("a grid that fits does not scroll") {
    Fixture f;
    Grid* grid = addGrid(f.root, 15);  // three rows: 510 px with its padding
    grid->height = SizeSpec::fixed(510);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 2);
    CHECK(grid->focusedIndex() == 10);
    CHECK(grid->scrollOffset() == doctest::Approx(0));
}

TEST_CASE("a grid shorter than one row puts each row at its top") {
    Fixture f;
    Grid* grid = addGrid(f.root, 20);
    grid->height = SizeSpec::fixed(100);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 8);
    CHECK(grid->focusedIndex() == 15);
    CHECK(grid->scrollOffset() == doctest::Approx(3 * 160));
}

TEST_CASE("a grid that shrinks comes back from past its new end") {
    Fixture f;
    Numbers* source = nullptr;
    Grid* grid = addGrid(f.root, 98, &source);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 25);
    source->size = 33;  // 7 rows
    grid->reload();
    f.settle();
    CHECK(grid->focusedIndex() == 32);
    CHECK(f.focus.focused() == grid->viewAt(32));
    CHECK(grid->scrollOffset() == doctest::Approx(5 * 160));
    source->size = 10;  // fits
    grid->reload();
    f.settle();
    CHECK(grid->scrollOffset() == doctest::Approx(0));
}

TEST_CASE("a grid that shrinks while it scrolls, the focus elsewhere, stays within its new end") {
    Fixture f;
    Numbers* source = nullptr;
    Grid* grid = addGrid(f.root, 98, &source);
    HList* row = addRow(f.root, 3);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 9);
    f.focus.move(Direction::Down);  // row 10, still scrolling
    REQUIRE(f.focus.focus(row));
    source->size = 33;
    grid->reload();
    f.settle();
    CHECK(grid->scrollOffset() == doctest::Approx(5 * 160));
}

TEST_CASE("a grid given a new source while it scrolls, the focus elsewhere, starts at the top") {
    Fixture f;
    Grid* grid = addGrid(f.root, 98);
    HList* row = addRow(f.root, 3);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 9);
    f.focus.move(Direction::Down);  // row 10, still scrolling
    REQUIRE(f.focus.focus(row));
    grid->setSource(std::make_unique<Numbers>(98));
    f.settle();
    CHECK(grid->scrollOffset() == doctest::Approx(0));
}

TEST_CASE("a grid's next page brings the focused row up to the top") {
    Fixture f;
    Numbers* source = nullptr;
    Grid* grid = addGrid(f.root, 30, &source);  // 6 rows, ending at the 4th
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 5);
    CHECK(grid->scrollOffset() == doctest::Approx(4 * 160));
    source->size = 60;
    grid->reload();
    f.settle();
    CHECK(grid->scrollOffset() == doctest::Approx(5 * 160));
}

namespace {

// frames until one row's scroll has ended, the grid reloaded at each of them or not
int framesToScroll(bool reloaded) {
    Fixture f;
    Grid* grid = addGrid(f.root, 98);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    REQUIRE(f.focus.move(Direction::Down));
    int frames = 0;
    for (; f.animator.active() && frames < 200; ++frames) {
        if (reloaded) {
            grid->reload();
        }
        f.animator.tick(1000.0f / 60.0f);
        f.root.place({0, 0, 1000, 700}, f.metrics);
    }
    CHECK(grid->scrollOffset() == doctest::Approx(160));
    return frames;
}

}  // namespace

TEST_CASE("a grid reloaded while it scrolls ends its scroll at the same time") {
    const int alone = framesToScroll(false);
    REQUIRE(alone > 5);
    CHECK(framesToScroll(true) == alone);
}

TEST_CASE("a grid that shrinks while it scrolls back up never shows past its new end") {
    Fixture f;
    Numbers* source = nullptr;
    Grid* grid = addGrid(f.root, 98, &source);
    f.settle();
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 12);
    for (int i = 0; i < 9; ++i) {
        REQUIRE(f.focus.move(Direction::Up));  // to row 3, in one scroll
    }
    source->size = 33;  // 7 rows, ending at the 6th: what it aims at stays, where it is does not
    grid->reload();
    while (f.animator.active()) {
        f.animator.tick(1000.0f / 60.0f);
        CHECK(grid->scrollOffset() <= doctest::Approx(5 * 160));
    }
    CHECK(grid->scrollOffset() == doctest::Approx(3 * 160));
}

TEST_CASE("nothing of the row above shows in a screen's video grid") {
    Fixture f;
    f.root.gap = playtube::ui::theme().spacingL;  // as on every screen that has one
    View* header = f.root.add<View>();
    header->height = SizeSpec::fixed(40);
    Grid* grid = playtube::app::addVideoGrid(f.root);
    grid->setSource(std::make_unique<Numbers>(30));
    f.settle();
    CHECK(grid->frame.y + grid->padding.top == doctest::Approx(40 + 32));  // the first row's place under the header
    REQUIRE(f.focus.focus(grid));
    press(f, Direction::Down, 2);
    const int above = grid->focusedIndex() - grid->columns;
    REQUIRE(grid->viewAt(above) != nullptr);
    CHECK(grid->viewAt(above)->frame.bottom() - grid->scrollOffset() <= doctest::Approx(0));
}

TEST_CASE("the focused row of a screen's video grid can always be read above the hints, large cards or not") {
    for (const bool large : {false, true}) {
        CAPTURE(large);
        playtube::app::setLargeCards(large);
        const float readable = 1080 - playtube::ui::kHintsReach;
        for (int header = 0; header <= 400; header += 25) {  // where the screens' grids start differs
            for (int rows = 1; rows <= 5; ++rows) {
                CAPTURE(header);
                CAPTURE(rows);
                Fixture f;
                f.root.gap = playtube::ui::theme().spacingL;
                f.root.add<View>()->height = SizeSpec::fixed(static_cast<float>(header));
                Grid* grid = playtube::app::addVideoGrid(f.root);
                grid->setSource(std::make_unique<Numbers>(rows * grid->columns));
                const auto settle = [&] {
                    for (int i = 0; i < 30; ++i) {
                        f.animator.tick(1000.0f / 60.0f);
                        f.root.place({0, 0, 1920, 1080}, f.metrics);
                    }
                };
                settle();
                const float stride = grid->itemSize.height + grid->spacing;
                const auto bottomOnScreen = [&](int row) {
                    return grid->frame.y + grid->padding.top + static_cast<float>(row) * stride + grid->itemSize.height -
                           grid->scrollOffset();
                };
                const bool allReadable = bottomOnScreen(rows - 1) <= readable;
                REQUIRE(f.focus.focus(grid));
                for (int row = 0; row < rows; ++row) {
                    if (row > 0) {
                        REQUIRE(f.focus.move(Direction::Down));
                        settle();
                    }
                    CHECK(bottomOnScreen(row) <= readable);
                    const float whole = grid->scrollOffset() / stride;
                    CHECK(whole == doctest::Approx(std::round(static_cast<double>(whole))));
                }
                if (allReadable) {
                    CHECK(grid->scrollOffset() == doctest::Approx(0));
                }
            }
        }
    }
    playtube::app::setLargeCards(true);
}
