#ifndef FIELDAUTOMATON_H
#define FIELDAUTOMATON_H

#include "Automaton.h"

class Mesh;

/**
 * @brief The FieldAutomaton acts on all the sources of its view (in its ViewSpace,
 * and not locked), by pushing their positions away from an area (or, when inverted, by pulling
 * them into an area). Inverted is the 'reverse' property of the Automaton.
 */
class FieldAutomaton : public Automaton
{
public:
    // position of a source at rest point p, given the current state of the field
    virtual glm::vec2 push (glm::vec2 p) const = 0;

protected:
    FieldAutomaton (View::Mode m, uint64_t id) : Automaton(m, id) {}
};

/**
 * @brief The HeartAutomaton is a disk with a ring beating around it:
 * the ring grows from the disk to a maximum radius and shrinks back at each cycle,
 * pushing away the sources (and bringing them back). The sources inside the disk
 * are not affected: they stay in place as long as they remain inside the disk.
 * Inverted, the ring shrinks from the maximum radius to the disk and back, pulling
 * the sources inside (and bringing them back); sources beyond the maximum radius
 * are not affected.
 * A thin echo ring next to the beating ring shows the direction of action
 * (outside when pushing, inside when pulling).
 * controls: [ C, P0, P1 ] the center, a point on the disk and a point at maximum radius
 */
class HeartAutomaton : public FieldAutomaton
{
public:
    HeartAutomaton (View::Mode m, uint64_t id = 0);

    Type type () const override { return AUTOMATON_HEART; }
    void reset (glm::vec2 center, float size) override;
    float curve (float u) const override;
    std::vector<float> events () const override;
    glm::vec2 push (glm::vec2 p) const override;
    bool touched (glm::vec2 p) const override;

protected:
    void motion () override;
    void rebuild () override;
    void constrain (int grip) override;
    glm::vec2 center () const override { return controls_[0]; }
    bool gripShown (size_t i) const override { return i > 0; }
    inline float innerRadius () const { return glm::distance(controls_[0], controls_[1]); }
    inline float maxRadius () const { return glm::distance(controls_[0], controls_[2]); }

    // current radius of the ring
    float radius_;
    Mesh *disk_;
    LineStrip *ring_;
    LineStrip *echo_;
    LineStrip *max_ring_;
};

/**
 * @brief The RiftAutomaton is a pair of lines separating from each other and
 * closing back at each cycle: no source can remain between the lines.
 * Inverted, the lines start at the maximum gap and close on the axis at each cycle,
 * pulling the sources between them onto the axis (and bringing them back).
 * The lines are drawn as brackets, with ticks pointing in the direction of action.
 * controls: [ C, E, G ] the center, the end of the lines and the maximum gap
 */
class RiftAutomaton : public FieldAutomaton
{
public:
    RiftAutomaton (View::Mode m, uint64_t id = 0);

    Type type () const override { return AUTOMATON_RIFT; }
    void reset (glm::vec2 center, float size) override;
    float curve (float u) const override;
    std::vector<float> events () const override;
    glm::vec2 push (glm::vec2 p) const override;
    bool touched (glm::vec2 p) const override;

protected:
    void motion () override;
    void rebuild () override;
    void constrain (int grip) override;
    glm::vec2 center () const override { return controls_[0]; }
    bool gripShown (size_t i) const override { return i > 0; }

    // unit vector along the lines
    glm::vec2 direction () const;

    // maximum and current half gap between the lines
    float halfgap_;
    float gap_;
    LineStrip *axis_;
    LineStrip *line_a_;
    LineStrip *line_b_;
};

#endif // FIELDAUTOMATON_H
