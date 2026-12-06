#ifndef PROFILE_H
#define PROFILE_H

#include <string>
#include <vector>

// A timed speed profile: a list of segments played one after the other.
// The text form is what travels in the profile_start message, for example
//   "step:40:2;sine:50:0.5:0:6;ramp:40:0:2;pause:1"
//   step:LEVEL:SECONDS                       hold LEVEL percent
//   ramp:FROM:TO:SECONDS                     straight line between two speeds
//   sine:AMPLITUDE:HERTZ:OFFSET:SECONDS      OFFSET + AMPLITUDE * sin(2 pi f t), t counted from the segment start
//   pause:SECONDS                            0 percent
// Speeds are percent, -100..100. After the last segment the speed is 0.
struct ProfileSegment {
    enum class Kind { Step, Ramp, Sine, Pause };
    Kind kind = Kind::Pause;
    double a = 0;        // step: level, ramp: from, sine: amplitude
    double b = 0;        // ramp: to, sine: frequency in Hz
    double c = 0;        // sine: offset
    double seconds = 0;
};

class Profile {
public:
    static constexpr std::size_t kMaxSegments = 32;
    static constexpr double kMaxSeconds = 300.0;   // whole profile
    static constexpr double kMaxHertz = 5.0;

    // Parses and checks the text form. On failure `error` says why and `out` is untouched.
    static bool parse(const std::string& text, Profile& out, std::string& error);

    bool empty() const { return segments_.empty(); }
    double totalSeconds() const { return total_; }
    // The wanted speed in percent `t` seconds after the start; 0 at or after the end.
    double speedAt(double t) const;

private:
    std::vector<ProfileSegment> segments_;
    double total_ = 0;
};

#endif
