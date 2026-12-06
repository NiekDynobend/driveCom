#include "drive/profile.h"

#include <cmath>
#include <cstdlib>
#include <sstream>

namespace {

const double kPi = 3.14159265358979323846;

bool parseNumber(const std::string& text, double& value)
{
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return end == text.c_str() + text.size() && std::isfinite(value);
}

std::vector<std::string> split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    std::string current;
    for (char ch : text) {
        if (ch == separator) {
            parts.push_back(current);
            current.clear();
        } else {
            current += ch;
        }
    }
    parts.push_back(current);
    return parts;
}

bool speedOk(double v)
{
    return v >= -100.0 && v <= 100.0;
}

}  // namespace

bool Profile::parse(const std::string& text, Profile& out, std::string& error)
{
    Profile result;
    const std::vector<std::string> parts = split(text, ';');
    for (const std::string& part : parts) {
        if (part.empty()) {
            continue;   // a trailing ';' is fine
        }
        if (result.segments_.size() >= kMaxSegments) {
            error = "Too many segments (maximum " + std::to_string(kMaxSegments) + ")";
            return false;
        }
        const std::vector<std::string> field = split(part, ':');
        const std::string& name = field[0];
        ProfileSegment seg;
        std::vector<double> n;
        for (std::size_t i = 1; i < field.size(); ++i) {
            double v = 0;
            if (!parseNumber(field[i], v)) {
                error = "Not a number in segment '" + part + "'";
                return false;
            }
            n.push_back(v);
        }
        if (name == "step" && n.size() == 2) {
            seg.kind = ProfileSegment::Kind::Step;
            seg.a = n[0];
            seg.seconds = n[1];
            if (!speedOk(seg.a)) {
                error = "Step level must be between -100 and 100";
                return false;
            }
        } else if (name == "ramp" && n.size() == 3) {
            seg.kind = ProfileSegment::Kind::Ramp;
            seg.a = n[0];
            seg.b = n[1];
            seg.seconds = n[2];
            if (!speedOk(seg.a) || !speedOk(seg.b)) {
                error = "Ramp speeds must be between -100 and 100";
                return false;
            }
        } else if (name == "sine" && n.size() == 4) {
            seg.kind = ProfileSegment::Kind::Sine;
            seg.a = n[0];
            seg.b = n[1];
            seg.c = n[2];
            seg.seconds = n[3];
            if (seg.a < 0 || std::fabs(seg.c) + seg.a > 100.0) {
                error = "Sine: offset plus amplitude must stay within 100 percent";
                return false;
            }
            if (seg.b <= 0 || seg.b > kMaxHertz) {
                error = "Sine frequency must be above 0 and at most " + std::to_string(static_cast<int>(kMaxHertz)) + " Hz";
                return false;
            }
        } else if (name == "pause" && n.size() == 1) {
            seg.kind = ProfileSegment::Kind::Pause;
            seg.seconds = n[0];
        } else {
            error = "Unknown or incomplete segment '" + part + "'";
            return false;
        }
        if (seg.seconds < 0.05) {
            error = "Every segment must last at least 0.05 s";
            return false;
        }
        result.total_ += seg.seconds;
        if (result.total_ > kMaxSeconds) {
            error = "The profile is longer than " + std::to_string(static_cast<int>(kMaxSeconds)) + " s";
            return false;
        }
        result.segments_.push_back(seg);
    }
    if (result.segments_.empty()) {
        error = "The profile is empty";
        return false;
    }
    out = result;
    return true;
}

double Profile::speedAt(double t) const
{
    if (t < 0 || t >= total_) {
        return 0;
    }
    double start = 0;
    for (const ProfileSegment& seg : segments_) {
        if (t < start + seg.seconds) {
            const double local = t - start;
            switch (seg.kind) {
            case ProfileSegment::Kind::Step:
                return seg.a;
            case ProfileSegment::Kind::Ramp:
                return seg.a + (seg.b - seg.a) * (local / seg.seconds);
            case ProfileSegment::Kind::Sine:
                return seg.c + seg.a * std::sin(2.0 * kPi * seg.b * local);
            case ProfileSegment::Kind::Pause:
                return 0;
            }
        }
        start += seg.seconds;
    }
    return 0;
}
