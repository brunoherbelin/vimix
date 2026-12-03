#ifndef PATHAUTOMATON_H
#define PATHAUTOMATON_H

#include <list>
#include <set>

#include "AutomatonMath.h"
#include "Automaton.h"

/**
 * @brief The AutomatonLink attaches an element of a source to the moving part of a PathAutomaton
 *
 * The element is either the source itself (moved as a whole), one of its
 * handles in the Geometry view (resize, rotate, crop, etc.), or a mixing group
 * in the Mixing view.
 * The displacement of the element is the displacement of the moving part of
 * the automaton since the link was established (mover - anchor).
 */
struct AutomatonLink
{
    // source linked, and Handles::Type of the element (-1 for the source itself)
    uint64_t source = 0;
    int handle = -1;
    // handle picked: its corner (rounded picking point), the picking point in handle
    // coordinates, and the point clicked in source coordinates (NB: rotation and scale
    // handles are grabbed on their corner of the source instead, see AutomatonRig;
    // in Mixing view, point is where the rotation icon of the group was clicked)
    glm::vec2 corner = glm::vec2(0.f);
    glm::vec2 pick = glm::vec2(0.f);
    glm::vec2 point = glm::vec2(0.f);
    // position of the moving part when the link was established
    glm::vec2 anchor = glm::vec2(0.f);

    // runtime (not saved): position of the linked element in the scene (for drawing),
    // and link acting (its source is in the ViewSpace of the automaton)
    glm::vec2 target = glm::vec2(0.f);
    bool active = true;

    bool sameElement (const AutomatonLink &other) const;
};

/**
 * @brief The PathAutomaton is an automaton with a moving part traveling on a path
 */
class PathAutomaton : public Automaton
{
public:
    // position of the moving part
    inline glm::vec2 mover () const { return mover_; }

    /**
     * @brief The Links give access to the links of a PathAutomaton: the links can be changed,
     * but not the list (links are added and removed by the PathAutomaton, which draws them)
     */
    class Links
    {
    public:
        explicit Links (std::list<AutomatonLink> &l) : list_(l) {}
        inline std::list<AutomatonLink>::iterator begin () const { return list_.begin(); }
        inline std::list<AutomatonLink>::iterator end () const { return list_.end(); }
        inline size_t size () const { return list_.size(); }
        inline bool empty () const { return list_.empty(); }
    private:
        std::list<AutomatonLink> &list_;
    };

    // links to sources (a source can be linked by several elements, an element only once)
    inline Links links () { return Links(links_); }
    inline const std::list<AutomatonLink> &links () const { return links_; }
    std::set<uint64_t> linkedSources () const;
    // link of the same element (nullptr if not linked)
    AutomatonLink *findLink (const AutomatonLink &link);
    void addLink (const AutomatonLink &link);
    void removeLink (const AutomatonLink &link);
    // update drawing of links (after targets were updated)
    void updateLinks ();
    // draw a line from mover to given point while user is creating a link
    void showLinking (bool on, glm::vec2 to = glm::vec2(0.f));

    int pick (glm::vec2 p) const override;
    bool touched (glm::vec2 p) const override;
    void accept (Visitor &v) override;

protected:
    PathAutomaton (View::Mode m, uint64_t id);

    // place the moving part, set the line of the path
    void setMover (glm::vec2 p);
    void setPath (const std::vector<glm::vec2> &path, bool loop = false);
    // create the drawing of links (when links are added or removed)
    void createLinkNodes ();

    glm::vec2 mover_;
    std::list<AutomatonLink> links_;
    // polyline of the path (as drawn)
    std::vector<glm::vec2> path_;
    bool path_loop_;

    // scene
    Symbol *mover_node_;
    LineStrip *path_node_;
    Group *links_node_;
    std::vector<LineStrip *> link_lines_;
    std::vector<Symbol *> link_points_;
    LineStrip *linking_line_;
};

/**
 * @brief The LinearAutomaton moves a circle back and forth on a line
 * controls: [ A, B ] the ends of the line
 */
class LinearAutomaton : public PathAutomaton
{
public:
    LinearAutomaton (View::Mode m, uint64_t id = 0);

    Type type () const override { return AUTOMATON_LINEAR; }
    void reset (glm::vec2 center, float size) override;
    float curve (float u) const override;
    std::vector<float> events () const override;

protected:
    void motion () override;
    void rebuild () override;
    glm::vec2 center () const override;
    bool gripBorder (size_t i) const override { return i + 1 == controls_.size(); }
};

/**
 * @brief The CircularAutomaton turns a circle around an ellipse
 * (clockwise by default, counter-clockwise if reverse)
 * controls: [ C, Rx, Ry ] the center and the ends of the two semi-axes:
 * moving Rx rotates the ellipse, Ry stays on the perpendicular axis
 */
class CircularAutomaton : public PathAutomaton
{
public:
    CircularAutomaton (View::Mode m, uint64_t id = 0);

    Type type () const override { return AUTOMATON_CIRCULAR; }
    void reset (glm::vec2 center, float size) override;
    float curve (float u) const override;
    std::vector<float> events () const override;

protected:
    void motion () override;
    void rebuild () override;
    void constrain (int grip) override;
    glm::vec2 center () const override { return controls_[0]; }
    bool gripShown (size_t i) const override { return i > 0; }
    // Ry is the starting point
    bool gripBorder (size_t i) const override { return i == 2; }
    // semi-axes of the ellipse (Ry is perpendicular to Rx)
    inline glm::vec2 axisX () const { return controls_[1] - controls_[0]; }
    inline glm::vec2 axisY () const { return controls_[2] - controls_[0]; }
};

/**
 * @brief The FreePathAutomaton moves a circle back and forth on a smooth path
 * passing through key points
 * controls: [ K0, K1, ... Kn ] the key points (at least 2)
 */
class FreePathAutomaton : public PathAutomaton
{
public:
    FreePathAutomaton (View::Mode m, uint64_t id = 0);

    Type type () const override { return AUTOMATON_PATH; }
    void reset (glm::vec2 center, float size) override;
    float curve (float u) const override;
    std::vector<float> events () const override;

    // any number of key points, at least 2
    bool acceptsControls (size_t n) const override { return n >= 2; }
    // add a key point after the last one, or remove the last one (at least 2 remain)
    void addKey ();
    void removeKey ();

    // buttons to add / remove key points are picked first (shown if selected)
    int pick (glm::vec2 p) const override;

protected:
    void motion () override;
    void rebuild () override;
    bool gripBorder (size_t i) const override { return i + 1 == controls_.size(); }
    void updateGrips () override;
    // position of the buttons, next to the end point
    glm::vec2 keyButton (bool add) const;
    inline bool keyButtonShown (bool add) const { return highlight_ && (add || controls_.size() > 2); }

    Symbol *add_key_;
    Symbol *remove_key_;

    // smooth path, and fractions of its length at key points
    AutomatonMath::ArcPath arc_;
    std::vector<float> key_fractions_;
};

#endif // PATHAUTOMATON_H
