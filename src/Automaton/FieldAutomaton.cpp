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

#include "defines.h"
#include "Scene/Scene.h"
#include "Scene/Primitives.h"
#include "Scene/Mesh.h"

#include "AutomatonMath.h"
#include "FieldAutomaton.h"

using namespace AutomatonMath;

#define RING_SAMPLES 72

static std::vector<glm::vec2> circle (glm::vec2 c, float r)
{
    std::vector<glm::vec2> path;
    for (size_t i = 0; i < RING_SAMPLES; ++i)
        path.push_back( ellipse(c, glm::vec2(r), float(i) / float(RING_SAMPLES)) );
    return path;
}

//
// HeartAutomaton
//

HeartAutomaton::HeartAutomaton (View::Mode m, uint64_t id) : FieldAutomaton(m, id),
    radius_(0.f), max_ring_(nullptr)
{
    period_ = 1.0;
    shape_ = SHAPE_PULSE;

    disk_ = new Mesh("mesh/disk.ply");
    disk_->translation_.z = 0.005f;
    root_->attach(disk_);

    ring_ = replaceLine(root_, nullptr, circle(glm::vec2(0.f), 1.f), AUTOMATON_LINE_WIDTH_MOTION, AUTOMATON_ALPHA_MOTION, true);
    ring_->translation_.z = 0.03f;
    echo_ = replaceLine(root_, nullptr, circle(glm::vec2(0.f), 1.f), AUTOMATON_LINE_WIDTH_ECHO, AUTOMATON_ALPHA_MOTION, true);
    echo_->translation_.z = 0.03f;

    reset(glm::vec2(0.f), 0.5f);
}

void HeartAutomaton::reset (glm::vec2 c, float size)
{
    controls_ = { c, c + glm::vec2(0.3f * size, 0.f), c + glm::vec2(size, 0.f) };
    rebuild();
}

void HeartAutomaton::constrain (int)
{
    // the maximum radius is beyond the disk radius
    const float r0 = std::max(0.01f, innerRadius());
    if (maxRadius() < r0 + 0.01f) {
        glm::vec2 d = controls_[2] - controls_[0];
        d = glm::length(d) > 1e-5f ? glm::normalize(d) : glm::vec2(1.f, 0.f);
        controls_[2] = controls_[0] + d * (r0 + 0.01f);
    }
}

void HeartAutomaton::rebuild ()
{
    const float r0 = innerRadius();
    disk_->translation_ = glm::vec3(controls_[0], 0.005f);
    disk_->scale_ = glm::vec3(r0, r0, 1.f);
    max_ring_ = replaceLine(root_, max_ring_, circle(controls_[0], maxRadius()), AUTOMATON_LINE_WIDTH_GUIDE, AUTOMATON_ALPHA_GUIDE, true);
    max_ring_->translation_.z = 0.02f;
}

void HeartAutomaton::motion ()
{
    const float r0 = innerRadius();
    const float r1 = maxRadius();
    // the ring grows from the disk, or shrinks from the maximum ring when inverted
    const float w = wave(float(progress_), shape_);
    radius_ = reverse_ ? r1 - (r1 - r0) * w : r0 + (r1 - r0) * w;
    setLine(ring_, circle(controls_[0], radius_));
    ring_->shader()->color = color(AUTOMATON_ALPHA_MOTION);
    setLineWidth(ring_, AUTOMATON_LINE_WIDTH_MOTION, true);
    // echo of the ring in the direction of action: outside (push), or inside when inverted (pull)
    const float tick = AUTOMATON_FIELD_TICK * uiscale_;
    setLine(echo_, circle(controls_[0], reverse_ ? std::max(radius_ - tick, 1e-3f) : radius_ + tick));
    echo_->shader()->color = color(AUTOMATON_ALPHA_MOTION);
    setLineWidth(echo_, AUTOMATON_LINE_WIDTH_ECHO);
    max_ring_->shader()->color = color(AUTOMATON_ALPHA_GUIDE);
    setLineWidth(max_ring_, AUTOMATON_LINE_WIDTH_GUIDE);
    disk_->shader()->color = color(AUTOMATON_ALPHA_FILL);
}

glm::vec2 HeartAutomaton::push (glm::vec2 p) const
{
    // inverted: sources between the ring and the maximum ring are pulled onto the ring
    if (reverse_)
        return pullRadial(p, controls_[0], radius_, maxRadius());
    // sources inside the disk are not affected (e.g. the heart was placed
    // above a source while disabled): they stay in place while they remain inside
    if (glm::distance(p, controls_[0]) < innerRadius())
        return p;
    // the others are pushed out of the ring
    return pushRadial(p, controls_[0], radius_);
}

bool HeartAutomaton::touched (glm::vec2 p) const
{
    // the disk, the beating ring or the maximum ring
    const float d = glm::distance(p, controls_[0]);
    const float tolerance = AUTOMATON_LINE_PICK * uiscale_;
    return Automaton::touched(p) || d < innerRadius()
           || std::abs(d - radius_) < tolerance || std::abs(d - maxRadius()) < tolerance;
}

float HeartAutomaton::curve (float u) const
{
    return wave(u, shape_);
}

std::vector<float> HeartAutomaton::events () const
{
    return { wavePeak(shape_) };
}

//
// RiftAutomaton
//

RiftAutomaton::RiftAutomaton (View::Mode m, uint64_t id) : FieldAutomaton(m, id),
    halfgap_(0.2f), gap_(0.f), axis_(nullptr)
{
    period_ = 2.0;
    shape_ = SHAPE_SMOOTH;

    // lines with a tick at each end (brackets)
    const std::vector<glm::vec2> p = { glm::vec2(0.f, 1.f), glm::vec2(0.f), glm::vec2(1.f, 0.f), glm::vec2(1.f, 1.f) };
    line_a_ = replaceLine(root_, nullptr, p, AUTOMATON_LINE_WIDTH_MOTION, AUTOMATON_ALPHA_MOTION);
    line_a_->translation_.z = 0.03f;
    line_b_ = replaceLine(root_, nullptr, p, AUTOMATON_LINE_WIDTH_MOTION, AUTOMATON_ALPHA_MOTION);
    line_b_->translation_.z = 0.03f;

    reset(glm::vec2(0.f), 0.5f);
}

void RiftAutomaton::reset (glm::vec2 c, float size)
{
    controls_ = { c, c + glm::vec2(size, 0.f), c + glm::vec2(0.f, 0.4f * size) };
    halfgap_ = 0.4f * size;
    rebuild();
}

glm::vec2 RiftAutomaton::direction () const
{
    const glm::vec2 d = controls_[1] - controls_[0];
    return glm::length(d) > 1e-5f ? glm::normalize(d) : glm::vec2(1.f, 0.f);
}

void RiftAutomaton::constrain (int grip)
{
    const glm::vec2 d = direction();
    const glm::vec2 n(-d.y, d.x);
    // the gap point is on the normal of the lines, at the maximum gap
    if (grip == 2 || grip == GRIP_NONE)
        halfgap_ = std::max(0.01f, glm::dot(controls_[2] - controls_[0], n));
    controls_[2] = controls_[0] + n * halfgap_;
    // the end point gives a minimum length
    if (glm::distance(controls_[0], controls_[1]) < 0.02f)
        controls_[1] = controls_[0] + d * 0.02f;
}

void RiftAutomaton::rebuild ()
{
    const glm::vec2 d = controls_[1] - controls_[0];
    axis_ = replaceLine(root_, axis_, { controls_[0] - d, controls_[1] }, AUTOMATON_LINE_WIDTH_GUIDE, AUTOMATON_ALPHA_GUIDE);
    axis_->translation_.z = 0.02f;
}

void RiftAutomaton::motion ()
{
    // the lines open from the axis, or close from the maximum gap when inverted
    const float w = wave(float(progress_), shape_);
    gap_ = halfgap_ * (reverse_ ? 1.f - w : w);
    const glm::vec2 d = controls_[1] - controls_[0];
    const glm::vec2 u = direction();
    const glm::vec2 n = glm::vec2(-u.y, u.x) * std::max(gap_, 1e-4f);
    // ticks at the ends of the lines point outward (push), or inward when inverted (pull)
    const glm::vec2 t = glm::vec2(-u.y, u.x) * (AUTOMATON_FIELD_TICK * uiscale_ * (reverse_ ? -1.f : 1.f));
    setLine(line_a_, { controls_[0] - d + n + t, controls_[0] - d + n, controls_[1] + n, controls_[1] + n + t });
    setLine(line_b_, { controls_[0] - d - n - t, controls_[0] - d - n, controls_[1] - n, controls_[1] - n - t });
    line_a_->shader()->color = color(AUTOMATON_ALPHA_MOTION);
    line_b_->shader()->color = color(AUTOMATON_ALPHA_MOTION);
    setLineWidth(line_a_, AUTOMATON_LINE_WIDTH_MOTION, true);
    setLineWidth(line_b_, AUTOMATON_LINE_WIDTH_MOTION, true);
    axis_->shader()->color = color(AUTOMATON_ALPHA_GUIDE);
    setLineWidth(axis_, AUTOMATON_LINE_WIDTH_GUIDE);
}

glm::vec2 RiftAutomaton::push (glm::vec2 p) const
{
    const glm::vec2 u = direction();
    // inverted: sources between the lines and the maximum gap are pulled onto the lines
    if (reverse_)
        return pullRift(p, controls_[0], std::atan2(u.y, u.x),
                        glm::distance(controls_[0], controls_[1]), gap_, halfgap_);
    return pushRift(p, controls_[0], std::atan2(u.y, u.x),
                    glm::distance(controls_[0], controls_[1]), gap_);
}

bool RiftAutomaton::touched (glm::vec2 p) const
{
    // the axis or the two lines (as drawn in motion)
    const glm::vec2 d = controls_[1] - controls_[0];
    const glm::vec2 u = direction();
    const glm::vec2 n = glm::vec2(-u.y, u.x) * std::max(gap_, 1e-4f);
    const float tolerance = AUTOMATON_LINE_PICK * uiscale_;
    return Automaton::touched(p)
           || distanceToPath(p, { controls_[0] - d, controls_[1] }) < tolerance
           || distanceToPath(p, { controls_[0] - d + n, controls_[1] + n }) < tolerance
           || distanceToPath(p, { controls_[0] - d - n, controls_[1] - n }) < tolerance;
}

float RiftAutomaton::curve (float u) const
{
    return wave(u, shape_);
}

std::vector<float> RiftAutomaton::events () const
{
    return { wavePeak(shape_) };
}
