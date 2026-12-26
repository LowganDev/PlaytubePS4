#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "ui/view.hpp"

namespace playtube::ui {

class DataSource {
public:
    virtual ~DataSource() = default;
    virtual int count() const = 0;
    virtual std::unique_ptr<View> create() = 0;
    virtual void bind(View& view, int index) = 0;
};

// Common base of HList and Grid: materializes only the visible items (plus one screen ahead), recycles the rest,
// remembers the focused index, scrolls with an animation.
class VirtualList : public View {
public:
    VirtualList(Size itemSize, float spacing);
    ~VirtualList() override;

    void setSource(std::unique_ptr<DataSource> source);
    DataSource* source() const { return source_.get(); }
    // after the data changed (count or content): rebinds, clamps the focus onto a live item
    virtual void reload();
    void onNearEnd(int threshold, std::function<void()> callback);
    void rearmNearEnd() { nearEndFiredAt_ = -1; }  // the callback may fire again for the same count
    void onFocusIndex(std::function<void(int)> callback);

    int focusedIndex() const { return focused_; }
    View* viewAt(int index) const;
    // the view of an item, made if needed (to focus an item far away: an A–Z jump)
    View* itemView(int index) { return index >= 0 && index < count() ? materialize(index) : nullptr; }
    int materializedCount() const { return static_cast<int>(visible_.size()); }
    float scrollOffset() const { return scroll_; }

    Size itemSize;
    float spacing;

    View* focusEntry() override;
    void onDescendantFocused(View* view) override;
    // the focused item last: it grows over its neighbours
    void draw(NVGcontext* vg) const override;
    // updates materialized items for all live lists whose visible range changed (avoids full-tree layout on ticks)
    static bool syncAll(TextMetrics& metrics);

protected:
    int count() const { return source_ ? source_->count() : 0; }
    int indexOf(const View* view) const;
    View* materialize(int index);
    void layout(TextMetrics& metrics) override;
    bool syncVisible(TextMetrics& metrics);
    void scrollTo(float target);

    virtual Rect itemRect(int index) const = 0;           // in content coordinates
    virtual void visibleRange(int& first, int& last) const = 0;
    virtual float scrollTargetFor(int index) const = 0;
    virtual float maxScroll() const = 0;

    float scroll_ = 0;
    float targetScroll_ = 0;
    int focused_ = 0;
    int lastFirst_ = 0;
    int lastLast_ = -1;
    Size laidOut_{-1, -1};

private:
    void recycle(int index);

    std::unique_ptr<DataSource> source_;
    std::map<int, View*> visible_;
    std::vector<std::unique_ptr<View>> pool_;
    int nearEndThreshold_ = 0;
    int nearEndFiredAt_ = -1;
    std::function<void()> nearEnd_;
    std::function<void(int)> focusIndex_;
};

class HList : public VirtualList {
public:
    HList(Size itemSize, float spacing);
    Size measure(Size available, TextMetrics& metrics) override;
    Point contentOffset() const override { return {-static_cast<float>(std::round(static_cast<double>(scroll_))), 0}; }
    Point targetContentOffset() const override { return {-targetScroll_, 0}; }
    View* navigate(View* from, Direction direction) override;

protected:
    Rect itemRect(int index) const override;
    void visibleRange(int& first, int& last) const override;
    float scrollTargetFor(int index) const override;
    float maxScroll() const override;
};

class Grid : public VirtualList {
public:
    Grid(Size itemSize, float spacing, int columns);
    int columns;
    void reload() override;
    Size measure(Size available, TextMetrics& metrics) override;
    Point contentOffset() const override { return {0, -static_cast<float>(std::round(static_cast<double>(scroll_)))}; }
    Point targetContentOffset() const override { return {0, -targetScroll_}; }
    View* navigate(View* from, Direction direction) override;

protected:
    Rect itemRect(int index) const override;
    void visibleRange(int& first, int& last) const override;
    float scrollTargetFor(int index) const override;
    float maxScroll() const override;
};

}  // namespace playtube::ui
