// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/waveform_zoom.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

bool WaveformZoom::move_to(double zoom, double from)
{
    zoom = std::clamp(zoom, 1.0, most_);
    from = std::clamp(from, 0.0, 1.0 - 1.0 / zoom);
    const bool other = zoom != zoom_ || from != from_;
    zoom_ = zoom;
    from_ = from;
    return other;
}

bool WaveformZoom::set_size(int width, double most)
{
    const bool other = width != width_;
    width_ = std::max(width, 0);
    most_ = std::max(most, 1.0);
    return move_to(zoom_, from_) || other;
}

bool WaveformZoom::show_all()
{
    return move_to(1.0, 0.0);
}

bool WaveformZoom::zoom_by(double factor, int x)
{
    if (!(factor > 0.0) || width_ <= 0) {
        return false;
    }
    const double part = static_cast<double>(std::clamp(x, 0, width_)) / width_;
    const double place = from_ + part / zoom_;
    const double zoom = std::clamp(zoom_ * factor, 1.0, most_);
    return move_to(zoom, place - part / zoom);
}

bool WaveformZoom::scroll_by(int pixels)
{
    return width_ > 0 && move_to(zoom_, from_ + pixels / whole_width());
}

bool WaveformZoom::reveal(double place)
{
    const double seen = 1.0 / zoom_;
    if (place >= from_ && place <= from_ + seen) {
        return false;
    }
    const double margin = seen / 8.0;
    return move_to(zoom_, place < from_ ? place - margin : place + margin - seen);
}

int WaveformZoom::x_of(double place) const noexcept
{
    return static_cast<int>(std::lround((std::clamp(place, 0.0, 1.0) - from_) * whole_width()));
}

double WaveformZoom::place_at(int x) const noexcept
{
    return width_ > 0 ? std::clamp(from_ + x / whole_width(), 0.0, 1.0) : 0.0;
}

} // namespace evenflow::app
