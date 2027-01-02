// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace evenflow::app {

// Which part of a waveform is in sight, and where its places are then (UI-171). A place is from 0,
// the start of the file, to 1, its end; x is in pixels from the left edge of what shows it.
class WaveformZoom {
public:
    // How wide it is drawn, and how many times as wide the whole may become. What is in sight
    // stays as far as it can. Each returns whether anything changed.
    bool set_size(int width, double most);
    bool show_all();
    // What is at `x` stays there.
    bool zoom_by(double factor, int x);
    bool scroll_by(int pixels);
    // Scrolls so far that a place is in sight, with some of what is beside it.
    bool reveal(double place);

    [[nodiscard]] bool shows_all() const noexcept { return zoom_ <= 1.0; }
    [[nodiscard]] double from() const noexcept { return from_; }
    [[nodiscard]] double to() const noexcept { return shows_all() ? 1.0 : from_ + 1.0 / zoom_; }
    // How wide the whole file would be.
    [[nodiscard]] double whole_width() const noexcept { return width_ * zoom_; }
    // Left of 0 or right of the width for one that is out of sight.
    [[nodiscard]] int x_of(double place) const noexcept;
    // Of 0 to 1.
    [[nodiscard]] double place_at(int x) const noexcept;

private:
    bool move_to(double zoom, double from);

    int width_ = 0;
    double most_ = 1.0;
    double zoom_ = 1.0;
    double from_ = 0.0;
};

} // namespace evenflow::app
