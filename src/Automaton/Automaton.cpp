/*
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2026 Bruno Herbelin <bruno.herbelin@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
**/

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

#include "IconsFontAwesome5.h"

#include "defines.h"
#include "Scene/Scene.h"
#include "Scene/Primitives.h"
#include "Scene/Decorations.h"
#include "Visitor/Visitor.h"
#include "Toolkit/BaseToolkit.h"
#include "Settings.h"

#include "AutomatonMath.h"
#include "PathAutomaton.h"
#include "FieldAutomaton.h"
#include "Automaton.h"

std::vector< std::pair<const char *, std::string> > Automaton::Types = {
    { ICON_FA_ARROWS_ALT_H, std::string(" Linear path") },
    { ICON_FA_CIRCLE_NOTCH, std::string(" Circular path") },
    { ICON_FA_BEZIER_CURVE, std::string("Free path") },
    { ICON_FA_DOT_CIRCLE,   std::string(" Radiant") },
    { ICON_FA_GRIP_LINES,   std::string(" Rift") }
};

std::vector< std::string > Automaton::Shapes = { "Linear", "Smooth", "Pulse" };

void Automaton::setName (const std::string &n)
{
    // one word: words are concatenated, the next words starting with a capital letter
    // (e.g. "Free path 1" -> "FreePath1", also converts names of older sessions)
    std::string word;
    bool capital = false;
    for (char c : BaseToolkit::validName(n)) {
        if ( std::isspace( (unsigned char) c ) )
            capital = !word.empty();
        else {
            if (capital)
                c = std::toupper( (unsigned char) c );
            word += c;
            capital = false;
        }
    }
    // keep the previous name if nothing remains (never empty)
    if (!word.empty())
        name_ = word;
    else if (name_.empty())
        name_ = "Kinetic";
}

Automaton *Automaton::create (Type t, View::Mode m, uint64_t id)
{
    if (!accepts(t, m))
        return nullptr;

    switch (t) {
    case AUTOMATON_LINEAR:
        return new LinearAutomaton(m, id);
    case AUTOMATON_CIRCULAR:
        return new CircularAutomaton(m, id);
    case AUTOMATON_PATH:
        return new FreePathAutomaton(m, id);
    case AUTOMATON_HEART:
        return new HeartAutomaton(m, id);
    case AUTOMATON_RIFT:
        return new RiftAutomaton(m, id);
    default:
        return nullptr;
    }
}

bool Automaton::accepts (Type t, View::Mode m)
{
    // path automatons in views where sources are moved in 2D or in depth
    if (t < AUTOMATON_HEART)
        return m == View::MIXING || m == View::GEOMETRY || m == View::LAYER;
    // field automatons only in 2D views
    if (t < AUTOMATON_INVALID)
        return m == View::MIXING || m == View::GEOMETRY;
    return false;
}

// first beat at or after given beat time (the same beat if on the beat)
static double nextBeat (double beats)
{
    return std::ceil(beats - 1e-6);
}

Automaton::Automaton (View::Mode m, uint64_t id) : id_(id), mode_(m), enabled_(true), viewspace_(0), interactive_(true),
    paused_(false), pausing_(false), resuming_(false), resume_at_(TIME_UNSET), stop_at_(TIME_UNSET),
    loop_(true), sync_(false), shot_(0.0), replay_(false), shot_from_(TIME_UNSET), halted_(false),
    time_(0.0), period_(4.0), offset_(0.0), shape_(AutomatonMath::SHAPE_LINEAR), reverse_(false), progress_(0.0),
    uiscale_(1.f), parent_(nullptr), hover_(GRIP_NONE), highlight_(false)
{
    if (id_ == 0)
        id_ = BaseToolkit::uniqueId();

    // frame_ is attached in the foreground of views, which can transform it
    // (e.g. Geometry view scales the nodes of its foreground to the aspect ratio
    // of the output): root_ compensates for it (see animate)
    frame_ = new Group;
    root_ = new Group;
    frame_->attach(root_);

    // grips on top of everything
    grips_ = new Group;
    grips_->translation_.z = 0.05f;
    root_->attach(grips_);
    move_grip_ = new Symbol(Symbol::SQUARE);
    move_grip_->translation_.z = 0.005f;
    grips_->attach(move_grip_);
    // border of the double diamond of the marked grip
    border_grip_ = new Symbol(Symbol::SQUARE);
    border_grip_->rotation_.z = glm::quarter_pi<float>();
    border_grip_->visible_ = false;
    grips_->attach(border_grip_);
}

Automaton::~Automaton ()
{
    if (parent_)
        parent_->detach(frame_);
    // deletes all children nodes
    delete frame_;
}

void Automaton::attachTo (Group *parent)
{
    if (parent_ != nullptr)
        parent_->detach(frame_);

    parent_ = parent;

    if (parent_ != nullptr)
        parent_->attach(frame_);
}

void Automaton::setViewSpace (uint v)
{
    viewspace_ = v < MAX_VIEWSPACE ? v : 0;
}

bool Automaton::visible () const
{
    return frame_->visible_;
}

void Automaton::setVisible (bool on)
{
    frame_->visible_ = on;
}

void Automaton::setEnabled (bool on)
{
    enabled_ = on;
}

void Automaton::setPaused (bool on)
{
    // (stop time is computed again in animate)
    stop_at_ = TIME_UNSET;
    if (on) {
        // playing one cycle: cannot pause
        if (!canPause())
            return;
        // pausing while waiting to resume: stay still
        // (one cycle playing while waiting to play again: continue)
        if (resuming_) {
            if (loop_ || shot_from_ == TIME_UNSET)
                paused_ = true;
            resuming_ = false;
            replay_ = false;
        }
        // playing: pause at next beat (see animate)
        else if (!paused_)
            pausing_ = true;
    }
    else {
        // playing while waiting to pause: continue
        if (pausing_)
            pausing_ = false;
        // resume at next possible beat (see animate)
        else if (paused_) {
            paused_ = false;
            setResuming(true);
        }
    }
}

void Automaton::hold ()
{
    paused_ = true;
    pausing_ = false;
    resuming_ = false;
    replay_ = false;
    stop_at_ = TIME_UNSET;
    shot_from_ = TIME_UNSET;
}

void Automaton::restart (double beats, bool phaselock)
{
    stop_at_ = TIME_UNSET;
    // stopped (or about to stop): back to the start and stay paused
    if (paused_ || pausing_) {
        rewind();
        return;
    }
    // one cycle: play again from the start, at the next beat if synced, now otherwise
    // (continues to play until then, see animate)
    if (!loop_) {
        replay_ = true;
        paused_ = false;
        pausing_ = false;
        setResuming(true);
        return;
    }
    // beat time where the cycle starts (the first cycle of the pattern, if any)
    const double r = repetition();
    double start = beats;
    // phase locked: next start of the cycle in phase (now if on it), the phase is unchanged
    if (phaselock)
        start = offset_ + r * std::ceil((beats - offset_) / r - 1e-6);
    // otherwise on the next beat, with the phase changed for the cycle to start on that beat
    else {
        start = nextBeat(beats);
        offset_ = start - r * std::floor(start / r);
    }
    // the state is the start of the cycle at that time
    time_ = start;
    // hold at start until then, and play (see animate)
    paused_ = false;
    pausing_ = false;
    resuming_ = true;
    resume_at_ = start;
}

void Automaton::rewind ()
{
    stop_at_ = TIME_UNSET;
    resume_at_ = TIME_UNSET;
    replay_ = false;
    shot_from_ = TIME_UNSET;
    // looping: start of the cycle (or of the pattern), the phase is unchanged
    if (loop_) {
        const double r = repetition();
        time_ = offset_ + r * std::floor((time_ - offset_) / r + 1e-6);
    }
    // one cycle: start of the shot
    else
        shot_ = 0.0;
    // state at the start now (e.g. the mover of paths), also if not active
    progress_ = 0.0;
    motion();
    // stopped (or about to stop): stay paused
    if (paused_ || pausing_)
        hold();
    // playing: play from the start (when the cycle comes back to the start, or at the next beat)
    else
        resuming_ = true;
}

void Automaton::changeMode (bool loop, bool sync)
{
    const bool was_loop = loop_;
    loop_ = loop;
    sync_ = sync;
    // compute again when to stop or to resume (see animate)
    stop_at_ = TIME_UNSET;
    resume_at_ = TIME_UNSET;
    // one cycle: start the shot from the current progress in the cycle
    if (was_loop && !loop_) {
        shot_ = progressAt(time_);
        shot_from_ = TIME_UNSET;
    }
    // looping again: at the same progress in the cycle (when paused)
    else if (!was_loop && loop_) {
        time_ = offset_ + std::min(shot_, 1.0) * period_;
        replay_ = false;
    }
}

void Automaton::setLoop (bool on)
{
    changeMode(on, sync_);
}

void Automaton::setSync (bool on)
{
    changeMode(loop_, on);
}

void Automaton::setShot (double u)
{
    shot_ = std::max(0.0, std::min(u, 1.0));
    shot_from_ = TIME_UNSET;
}

void Automaton::setPeriod (double p)
{
    // a period is at least 1/16th of a beat
    period_ = std::max(p, 1.0 / 16.0);
    stop_at_ = TIME_UNSET;
    // a shot playing continues at the same progress
    if (shot_from_ != TIME_UNSET)
        shot_from_ = time_ - shot_ * period_;
}

void Automaton::setOffset (double o)
{
    offset_ = o;
    stop_at_ = TIME_UNSET;
}

void Automaton::setPattern (const std::vector<bool> &steps)
{
    if (steps.size() > MAX_PATTERN)
        return;
    if (!steps.empty() && std::find(steps.begin(), steps.end(), true) == steps.end())
        return;
    // (a single cycle is no pattern)
    pattern_ = steps.size() > 1 ? steps : std::vector<bool>();
    // compute again when to stop or to resume (see animate)
    stop_at_ = TIME_UNSET;
    resume_at_ = TIME_UNSET;
}

double Automaton::repetition () const
{
    if (!loop_ || pattern_.empty())
        return period_;
    return period_ * double(pattern_.size());
}

double Automaton::progressAt (double beats) const
{
    // cycle of the pattern at that time: holding at the start if not played
    if (loop_ && !pattern_.empty()) {
        const double n = double(pattern_.size());
        double c = AutomatonMath::cycle(beats, period_, offset_);
        c -= n * std::floor(c / n);
        if (!pattern_[std::min(size_t(c), pattern_.size() - 1)])
            return 0.0;
    }
    return AutomatonMath::progress(beats, period_, offset_);
}

void Automaton::setControls (const std::vector<glm::vec2> &c)
{
    if (!acceptsControls(c.size()))
        return;
    controls_ = c;
    constrain(GRIP_NONE);
    rebuild();
}

bool Automaton::active () const
{
    return enabled_ && !Settings::application.automatons_disabled;
}

glm::vec4 Automaton::color (float alpha) const
{
    if (!active())
        alpha *= AUTOMATON_ALPHA_DISABLED;
    else if (highlight_)
        alpha = std::min(1.f, alpha * AUTOMATON_ALPHA_HIGHLIGHT);
    if (!interactive_)
        alpha *= AUTOMATON_ALPHA_VIEWSPACE;
    return glm::vec4(COLOR_AUTOMATON, alpha);
}

glm::vec2 Automaton::center () const
{
    glm::vec2 c(0.f);
    for (auto &p : controls_)
        c += p;
    if (!controls_.empty())
        c /= float(controls_.size());
    return c;
}

void Automaton::animate (double beats, float uiscale, bool phaselock)
{
    uiscale_ = uiscale;
    // cancel the transform of the frame by the view
    root_->scale_ = glm::vec3( 1.f / std::max(std::abs(frame_->scale_.x), 1e-3f),
                               1.f / std::max(std::abs(frame_->scale_.y), 1e-3f), 1.f );
    root_->translation_ = glm::vec3( -frame_->translation_.x * root_->scale_.x,
                                     -frame_->translation_.y * root_->scale_.y, 0.f );
    // disabled: the motion stops immediately where it is (the play status is unchanged)
    if (!active()) {
        halted_ = true;
        motion();
        updateGrips();
        return;
    }
    // enabled again: continue from where the motion stopped
    if (halted_)
        unhalt(beats);
    // one cycle (not looping): a shot on its own clock, from the start to the end
    // of the cycle, not aligned with cycles in beats (the phase is not used, and
    // never shifted). It starts at the next beat if synced, now otherwise.
    if (!loop_) {
        time_ = beats;
        // (pause pending when changed from loop)
        if (pausing_) {
            pausing_ = false;
            paused_ = true;
            shot_from_ = TIME_UNSET;
        }
        // playing: beat time of the start of the shot
        if (!paused_ && !resuming_ && shot_from_ == TIME_UNSET)
            shot_from_ = beats - shot_ * period_;
        // waiting to play (again)
        if (resuming_) {
            if (resume_at_ == TIME_UNSET)
                resume_at_ = sync_ ? nextBeat(beats) : beats;
            if (beats >= resume_at_) {
                // from the start if played again, or if at the end
                if (replay_ || shot_ >= 1.0)
                    shot_ = 0.0;
                shot_from_ = resume_at_ - shot_ * period_;
                resuming_ = false;
                replay_ = false;
                resume_at_ = TIME_UNSET;
            }
        }
        // the shot plays (also while waiting to play again) until its end
        if (shot_from_ != TIME_UNSET) {
            shot_ = std::max(0.0, std::min(1.0, (beats - shot_from_) / period_));
            if (shot_ >= 1.0) {
                shot_from_ = TIME_UNSET;
                if (!resuming_)
                    paused_ = true;
            }
        }
        // (guard against 1.0, the progress in a cycle)
        progress_ = std::min(shot_, std::nextafter(1.0, 0.0));
        motion();
        updateGrips();
        return;
    }
    // duration of the loop: the cycle, or all cycles of the pattern
    const double r = repetition();
    if (resuming_) {
        // first beat time from which the motion can continue where it stopped
        // (resume immediately if on the same beat)
        if (resume_at_ == TIME_UNSET) {
            // phase locked: when the cycle (or pattern) comes back to the point where it stopped
            if (phaselock)
                resume_at_ = time_ + r * std::ceil((beats - time_) / r - 1e-6);
            // otherwise the delay is a whole number of beats
            else
                resume_at_ = time_ + std::ceil(beats - time_ - 1e-6);
        }
        if (beats >= resume_at_) {
            // shift the phase by the delay (modulo the loop to keep it small)
            // NB: no shift if phase locked (delay is a whole number of loops)
            if (!phaselock) {
                double o = offset_ + (resume_at_ - time_);
                o -= r * std::floor(o / r);
                // keep a negative offset for display if it was
                if (offset_ < 0.0 && o > 0.0)
                    o -= r;
                offset_ = o;
            }
            resuming_ = false;
            resume_at_ = TIME_UNSET;
        }
    }
    if (!paused_ && !resuming_) {
        // pause pending: play until the next beat (immediately if on the beat), then pause
        if (pausing_) {
            if (stop_at_ == TIME_UNSET)
                stop_at_ = nextBeat(beats);
            if (beats >= stop_at_) {
                beats = stop_at_;
                paused_ = true;
                pausing_ = false;
                stop_at_ = TIME_UNSET;
            }
        }
        time_ = beats;
    }
    progress_ = progressAt(time_);
    motion();
    updateGrips();
}

void Automaton::unhalt (double beats)
{
    halted_ = false;

    // a pause requested while halted: stay paused
    if (pausing_) {
        paused_ = true;
        pausing_ = false;
        stop_at_ = TIME_UNSET;
    }

    // a play (or restart) requested while halted, and time to resume already passed:
    // compute again the beat time to resume (see animate)
    if (resuming_ && resume_at_ != TIME_UNSET && resume_at_ < beats)
        resume_at_ = TIME_UNSET;

    if (paused_ || resuming_)
        return;

    // shot playing: continue now from where it stopped (its start time is computed again)
    if (!loop_)
        shot_from_ = TIME_UNSET;
    // looping: resume as when playing after a pause, i.e. at the next beat or, if the
    // phase is locked, when the cycle comes back to where it stopped (no jump)
    else
        setResuming(true);
}

void Automaton::updateGrips ()
{
    // as many grips as controls
    while (grip_nodes_.size() < controls_.size()) {
        // diamond: square turned by 45 degrees (like handles to change shape in Geometry view)
        Symbol *d = new Symbol(Symbol::SQUARE_POINT);
        d->rotation_.z = glm::quarter_pi<float>();
        grips_->attach(d);
        grip_nodes_.push_back(d);
    }
    while (grip_nodes_.size() > controls_.size()) {
        grips_->detach(grip_nodes_.back());
        delete grip_nodes_.back();
        grip_nodes_.pop_back();
    }

    const float s = AUTOMATON_GRIP_SIZE / AUTOMATON_MESH_POINT_SIZE * uiscale_;
    border_grip_->visible_ = false;
    for (size_t i = 0; i < grip_nodes_.size(); ++i) {
        Symbol *d = grip_nodes_[i];
        const float h = hover_ == int(i) ? AUTOMATON_GRIP_HOVER_SCALE : 1.f;
        d->visible_ = gripShown(i);
        d->translation_ = glm::vec3(controls_[i], 0.f);
        d->scale_ = glm::vec3(s, s, 1.f) * h;
        d->color = color(hover_ == int(i) ? AUTOMATON_ALPHA_HOVER : AUTOMATON_ALPHA_GRIP);
        // marked grip: filled diamond surrounded by a larger border
        if (gripBorder(i)) {
            const float b = AUTOMATON_GRIP_BORDER * AUTOMATON_GRIP_SIZE / AUTOMATON_MESH_SQUARE_SIZE * uiscale_ * h;
            border_grip_->visible_ = d->visible_;
            border_grip_->translation_ = d->translation_;
            border_grip_->scale_ = glm::vec3(b, b, 1.f);
            border_grip_->color = d->color;
        }
    }

    const float c = AUTOMATON_MOVER_SIZE / AUTOMATON_MESH_CROSS_SIZE * uiscale_ * (hover_ == GRIP_MOVE ? AUTOMATON_GRIP_HOVER_SCALE : 1.f);
    move_grip_->translation_ = glm::vec3(center(), 0.005f);
    move_grip_->scale_ = glm::vec3(c, c, 1.f);
    move_grip_->color = color(hover_ == GRIP_MOVE ? AUTOMATON_ALPHA_HOVER : AUTOMATON_ALPHA_GRIP_MOVE);
}

int Automaton::pick (glm::vec2 p) const
{
    // control points first
    for (size_t i = 0; i < controls_.size(); ++i) {
        if (gripShown(i) && glm::distance(p, controls_[i]) < AUTOMATON_GRIP_PICK * uiscale_)
            return int(i);
    }
    // move all
    if (glm::distance(p, center()) < AUTOMATON_MOVE_PICK * uiscale_)
        return GRIP_MOVE;
    return GRIP_NONE;
}

void Automaton::grab (int grip, const std::vector<glm::vec2> &stored, glm::vec2 delta)
{
    if (stored.size() != controls_.size())
        return;

    if (grip == GRIP_MOVE) {
        for (size_t i = 0; i < controls_.size(); ++i)
            controls_[i] = stored[i] + delta;
    }
    else if (grip >= 0 && grip < int(controls_.size())) {
        controls_ = stored;
        controls_[grip] = stored[grip] + delta;
    }
    else
        return;

    constrain(grip);
    rebuild();
}

void Automaton::accept (Visitor &v)
{
    v.visit(*this);
}

// path of a line without degenerated segments (at least 2 points, not on top of each other)
static std::vector<glm::vec2> linePath (const std::vector<glm::vec2> &path)
{
    std::vector<glm::vec2> p = path;
    if (p.size() < 2)
        p.resize(2, p.empty() ? glm::vec2(0.f) : p.front());
    for (size_t i = 1; i < p.size(); ++i) {
        if (glm::distance(p[i], p[i-1]) < 1e-5f)
            p[i] += glm::vec2(1e-4f, 1e-4f);
    }
    return p;
}

LineStrip *Automaton::replaceLine (Group *parent, LineStrip *line, const std::vector<glm::vec2> &path,
                                   float width, float alpha, bool loop) const
{
    glm::vec4 c(COLOR_AUTOMATON, alpha);
    width *= uiscale_;
    if (line) {
        c = line->shader()->color;
        width = line->lineWidth();
        parent->detach(line);
        delete line;
    }
    const std::vector<glm::vec2> p = linePath(path);
    LineStrip *l = loop ? new LineLoop(p, width) : new LineStrip(p, width);
    l->shader()->color = c;
    parent->attach(l);
    return l;
}

void Automaton::setLine (LineStrip *line, const std::vector<glm::vec2> &path)
{
    if (line)
        line->changePath( linePath(path) );
}

void Automaton::setLineWidth (LineStrip *line, float width, bool main) const
{
    const float w = width * uiscale_ * (main && !highlight_ ? AUTOMATON_LINE_UNSELECTED : 1.f);
    // (the line is rebuilt when its width changes: when zooming or selecting)
    if (line && std::abs(line->lineWidth() - w) > 1e-3f * w)
        line->setLineWidth(w);
}
