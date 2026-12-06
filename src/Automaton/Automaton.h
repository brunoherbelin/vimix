#ifndef AUTOMATON_H
#define AUTOMATON_H

#include <string>
#include <vector>
#include <glm/glm.hpp>

#include "View/View.h"

class Group;
class Symbol;
class LineStrip;
class Visitor;

/**
 * @brief An Automaton is an animated system placed in a View (Mixing, Geometry or Layer),
 * drawn in the scene of the view, which moves the sources as if the user was moving them.
 *
 * Its timing is given in beats of the Metronome: a cycle of the automaton lasts
 * 'period' beats. A looping automaton repeats its cycle, shifted by 'offset' beats,
 * with a progress computed from the absolute beat time of the Metronome. Otherwise,
 * it plays one cycle (a shot) on its own clock, from the start to the end, and pauses.
 *
 * The geometry of an automaton is defined by its 'controls': a list of points
 * in the scene coordinates of its view (e.g. the two ends of a line), which the
 * user can grab with grips drawn in the view.
 *
 * Automatons are owned by the AutomatonRig of a Session, which applies
 * their effect on the sources (see AutomatonRig.h)
 */
class Automaton
{
public:

    typedef enum {
        AUTOMATON_LINEAR = 0,
        AUTOMATON_CIRCULAR,
        AUTOMATON_PATH,
        AUTOMATON_HEART,
        AUTOMATON_RIFT,
        AUTOMATON_INVALID
    } Type;
    // icon and name of each type, and names of the shapes of motion (see AutomatonMath::Shape)
    static std::vector< std::pair<const char *, std::string> > Types;
    static std::vector< std::string > Shapes;

    // create an automaton of given type, if it can be placed in the view
    static Automaton *create (Type t, View::Mode m, uint64_t id = 0);
    static bool accepts (Type t, View::Mode m);

    virtual ~Automaton ();
    virtual Type type () const = 0;

    // properties
    // NB: the name identifies the automaton in OSC messages: it is made of one word
    // (spaces removed, words capitalized e.g. "Free path" -> "FreePath", no '/')
    inline uint64_t id () const { return id_; }
    inline View::Mode mode () const { return mode_; }
    inline std::string name () const { return name_; }
    void setName (const std::string &n);
    inline bool enabled () const { return enabled_; }
    void setEnabled (bool on);
    // acting on sources: enabled, and automatons not all disabled (global setting)
    bool active () const;
    // an automaton acts only on the sources of its ViewSpace, is shown in views only if its
    // ViewSpace is shown, and can be edited only if its ViewSpace is the only one shown
    inline uint viewSpace () const { return viewspace_; }
    void setViewSpace (uint v);
    bool visible () const;
    void setVisible (bool on);
    inline bool interactive () const { return interactive_; }
    inline void setInteractive (bool on) { interactive_ = on; }

    // A paused automaton stays still but keeps acting on sources.
    // Pause waits for the next beat (pausing), and play waits for the beat where the
    // motion can resume (resuming): the next beat (shifting the phase of the cycle by
    // whole beats), or, if the phase is locked, when the cycle comes back to the point
    // where it stopped (the phase is unchanged). Either can be cancelled while pending.
    // A shot (one cycle, not looping) cannot be paused: it plays to its end.
    // Beat times of stop and resume are valid while pending, after first animate.
    inline bool paused () const { return paused_; }
    void setPaused (bool on);
    inline bool canPause () const { return loop_ || paused_ || resuming_; }
    inline bool pausing () const { return pausing_; }
    inline double stopTime () const { return stop_at_; }
    inline bool resuming () const { return resuming_; }
    inline void setResuming (bool on) { resuming_ = on; resume_at_ = TIME_UNSET; }
    inline double resumeTime () const { return resume_at_; }
    // pause immediately (e.g. when loading)
    void hold ();
    // looping: back to the start of the cycle, and play from there at the next beat (the
    // phase changes to start on that beat), or, if the phase is locked, at the next start
    // of the cycle (the phase is unchanged)
    // shot: play again from the start (at the next beat if synced, now otherwise)
    // paused (or pausing): rewind, and stay paused
    void restart (double beats, bool phaselock);
    // back to the start of the cycle (phase unchanged) or of the shot now (state updated
    // immediately, even if not active, e.g. before disabling all): stay paused if paused (or pausing), otherwise
    // play from the start when possible (as when resuming, see setPaused)
    void rewind ();
    // loop, or play a shot synced to beat (starting at the next beat) or not (starting now)
    // NB: a shot is never aligned with the cycles of beats (the phase is not used)
    inline bool loop () const { return loop_; }
    void setLoop (bool on);
    inline bool sync () const { return sync_; }
    void setSync (bool on);
    // progress in the shot, from 0 (start) to 1 (end)
    inline double shot () const { return shot_; }
    void setShot (double u);

    // timing (in beats), and shape of the motion
    // (reverse direction: meaning depends on type, e.g. counter-clockwise for circular)
    inline double period () const { return period_; }
    void setPeriod (double p);
    inline double offset () const { return offset_; }
    void setOffset (double o);
    inline int shape () const { return shape_; }
    inline void setShape (int s) { shape_ = s; }
    inline bool reverse () const { return reverse_; }
    inline void setReverse (bool on) { reverse_ = on; }

    // pattern of the loop: a sequence of cycles, played (true) or holding at the start of
    // the cycle (false), e.g. 1100: two cycles of motion, then nothing for two cycles.
    // The whole pattern repeats, shifted by 'offset'. Not used for one cycle (shot).
    // Empty if none (also given a single cycle), at most MAX_PATTERN cycles, at least
    // one played (otherwise ignored)
    static constexpr size_t MAX_PATTERN = 16;
    inline const std::vector<bool> &pattern () const { return pattern_; }
    void setPattern (const std::vector<bool> &steps);
    // duration in beats of the loop: the period, times the number of cycles of the pattern
    // (the period for one cycle)
    double repetition () const;
    // progress [0 1[ in the cycle when looping at given beat time (0 if not played in the pattern)
    double progressAt (double beats) const;

    // geometry: control points in scene coordinates of the view (ignored if their number
    // is not accepted), and default geometry centered on given point, of given size
    inline const std::vector<glm::vec2> &controls () const { return controls_; }
    void setControls (const std::vector<glm::vec2> &c);
    virtual bool acceptsControls (size_t n) const { return n == controls_.size(); }
    virtual void reset (glm::vec2 center, float size) = 0;

    // compute the state of the automaton at given beat time, and update graphics
    // (uiscale is the inverse of the zoom of the view, to draw grips at constant size;
    // phaselock: play resumes in phase with the cycle, see setPaused)
    void animate (double beats, float uiscale, bool phaselock);
    // beat time of the current state (frozen while paused), and progress [0 1] in the cycle
    inline double time () const { return time_; }
    inline void setTime (double t) { time_ = t; }
    inline double progress () const { return progress_; }
    // value [0 1] of the motion at given fraction of the cycle (to draw timelines),
    // and fractions of the cycle where remarkable events occur (bounce, key point, peak)
    virtual float curve (float u) const = 0;
    virtual std::vector<float> events () const { return std::vector<float>(); }

    // node to draw in the scene of the view
    inline Group *root () const { return root_; }
    void attachTo (Group *parent);
    inline Group *parent () const { return parent_; }

    // grips for user interaction (point given in scene coordinates)
    // grips >= 0 are the control points; buttons are clicked, not dragged
    enum { GRIP_NONE = -1, GRIP_MOVE = -2, GRIP_MOVER = -3, GRIP_ADD_KEY = -4, GRIP_REMOVE_KEY = -5 };
    virtual int pick (glm::vec2 p) const;
    // any part of the drawing under point (grips, lines, shapes), to select the automaton
    virtual bool touched (glm::vec2 p) const { return pick(p) != GRIP_NONE; }
    // move grip by delta, from the stored controls (at the start of grab)
    void grab (int grip, const std::vector<glm::vec2> &stored, glm::vec2 delta);
    inline void hover (int grip) { hover_ = grip; }
    // emphasize the drawing (e.g. selected in the control window)
    inline void setHighlight (bool on) { highlight_ = on; }

    virtual void accept (Visitor &v);

    // undefined beat time
    static constexpr double TIME_UNSET = -1e300;

protected:
    Automaton (View::Mode m, uint64_t id);

    // update state and moving graphics according to progress_
    virtual void motion () = 0;
    // update static graphics according to controls_
    virtual void rebuild () = 0;
    // apply constraints on controls after grip was moved
    virtual void constrain (int) {}
    // position of the grip to move the whole automaton
    virtual glm::vec2 center () const;
    // control points hidden (e.g. when same as center), or marked with a border
    // (double diamond, e.g. end of an open path)
    virtual bool gripShown (size_t) const { return true; }
    virtual bool gripBorder (size_t) const { return false; }
    virtual void updateGrips ();
    // change loop and sync modes (switching to or from the shot)
    void changeMode (bool loop, bool sync);

    // utilities to replace a line in a group, or to set its path (same number of points)
    // (a line replaced keeps its color and width, a new line is given width and alpha)
    LineStrip *replaceLine (Group *parent, LineStrip *line, const std::vector<glm::vec2> &path,
                            float width, float alpha, bool loop = false) const;
    static void setLine (LineStrip *line, const std::vector<glm::vec2> &path);
    // width of a line, independent of the zoom of the view (like grips, see animate);
    // a main line is thinner if the automaton is not selected (highlighted)
    void setLineWidth (LineStrip *line, float width, bool main = false) const;
    // color of the drawing of the automaton
    glm::vec4 color (float alpha) const;

    // properties
    uint64_t id_;
    std::string name_;
    View::Mode mode_;
    bool enabled_;
    uint viewspace_;
    bool interactive_;

    // play state, and shot (one cycle): progress, played again, beat time of its start
    bool paused_;
    bool pausing_;
    bool resuming_;
    double resume_at_;
    double stop_at_;
    bool loop_;
    bool sync_;
    double shot_;
    bool replay_;
    double shot_from_;
    // motion stopped because not active (disabled), until active again
    bool halted_;
    void unhalt (double beats);

    // timing, geometry and state
    double time_;
    double period_;
    double offset_;
    int shape_;
    bool reverse_;
    std::vector<bool> pattern_;
    std::vector<glm::vec2> controls_;
    double progress_;

    // scene (frame_ is attached to the view, root_ cancels its transform)
    float uiscale_;
    Group *frame_;
    Group *root_;
    Group *parent_;
    Group *grips_;
    std::vector<Symbol *> grip_nodes_;
    Symbol *move_grip_;
    Symbol *border_grip_;
    int hover_;
    bool highlight_;
};

#endif // AUTOMATON_H
