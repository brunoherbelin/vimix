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
 * 'period' beats, shifted by 'offset' beats. The progress in the cycle is
 * computed from the absolute beat time of the Metronome.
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

    // types of sub-classes of automatons
    typedef enum {
        AUTOMATON_LINEAR = 0,
        AUTOMATON_CIRCULAR,
        AUTOMATON_PATH,
        AUTOMATON_HEART,
        AUTOMATON_RIFT,
        AUTOMATON_INVALID
    } Type;
    // icon and name of each type
    static std::vector< std::pair<const char *, std::string> > Types;
    // names of the shapes of motion (see AutomatonMath::Shape)
    static std::vector< std::string > Shapes;

    // create an automaton of given type, for the given view
    static Automaton *create (Type t, View::Mode m, uint64_t id = 0);
    // can an automaton of type t be placed in view m
    static bool accepts (Type t, View::Mode m);

    virtual ~Automaton ();

    virtual Type type () const = 0;
    // field automatons act on all sources of the view; others act on linked sources
    virtual bool field () const { return false; }

    // properties
    inline uint64_t id () const { return id_; }
    inline View::Mode mode () const { return mode_; }
    inline std::string name () const { return name_; }
    // NB: the name identifies the automaton in OSC messages: it is made of one word
    // (spaces removed, words capitalized e.g. "Free path" -> "FreePath", no '/')
    void setName (const std::string &n);
    inline bool enabled () const { return enabled_; }
    void setEnabled (bool on);
    // ViewSpace : an automaton acts only on the sources of its ViewSpace,
    // and is shown in views only if its ViewSpace is shown
    inline uint viewSpace () const { return viewspace_; }
    void setViewSpace (uint v);
    // drawn in its view (NB: hidden automatons cannot be picked)
    bool visible () const;
    void setVisible (bool on);
    // the user can interact with the automaton in its view only if its ViewSpace
    // is the only one shown (otherwise it is drawn semi-transparent)
    inline bool interactive () const { return interactive_; }
    inline void setInteractive (bool on) { interactive_ = on; }
    // acting on sources: enabled, and automatons not all disabled
    // (global setting: shown as disabled and not acting, but still animated and editable)
    bool active () const;

    // A paused automaton stays still but keeps acting on sources.
    // Pause waits for the next beat (pausing), and play waits for the beat where the
    // motion can resume (resuming): the next beat (shifting the phase of the cycle by
    // whole beats), or, if the phase is locked, when the cycle comes back to the point
    // where it stopped (the phase is unchanged). Either can be cancelled while pending.
    inline bool paused () const { return paused_; }
    void setPaused (bool on);
    // a cycle playing once (not looping) cannot be paused: it plays to its end
    // (but play waiting to start can be cancelled)
    inline bool canPause () const { return loop_ || paused_ || resuming_; }
    // waiting for the next beat to pause
    inline bool pausing () const { return pausing_; }
    // beat time when motion will stop (valid while pausing, after first animate)
    inline double stopTime () const { return stop_at_; }
    // pause immediately (e.g. when loading)
    void hold ();
    // waiting for the next beat to resume after pause
    inline bool resuming () const { return resuming_; }
    inline void setResuming (bool on) { resuming_ = on; resume_at_ = RESUME_UNSET; }
    // beat time when motion will resume (valid while resuming, after first animate)
    inline double resumeTime () const { return resume_at_; }
    // start the cycle at the next beat (holding at start until then), and play
    // (the phase of the cycle changes to start on that beat)
    // One cycle: play again from the start (at the next beat if synced, now otherwise)
    void restart (double beats);
    // A looping automaton repeats its cycle indefinitely. Otherwise, it plays one cycle
    // (a shot), from the start to the end, on its own clock (see sync), and pauses
    inline bool loop () const { return loop_; }
    void setLoop (bool on);
    // Sync to beat (one cycle only): the shot starts at the next beat, or now otherwise.
    // In both cases, the shot is not aligned with the cycles of beats (the phase is
    // not used, and never shifted). Looping is always synced.
    inline bool sync () const { return sync_; }
    void setSync (bool on);
    // progress in the single shot, from 0 (start) to 1 (end)
    inline double shot () const { return shot_; }
    void setShot (double u);

    // timing (in beats)
    inline double period () const { return period_; }
    void setPeriod (double p);
    inline double offset () const { return offset_; }
    void setOffset (double o);
    inline int shape () const { return shape_; }
    inline void setShape (int s) { shape_ = s; }
    // direction (meaning depends on type, e.g. clockwise for circular)
    inline bool reverse () const { return reverse_; }
    inline void setReverse (bool on) { reverse_ = on; }

    // geometry: control points in scene coordinates of the view
    inline const std::vector<glm::vec2> &controls () const { return controls_; }
    void setControls (const std::vector<glm::vec2> &c);
    // default geometry centered on given point, of given size
    virtual void reset (glm::vec2 center, float size) = 0;

    // compute the state of the automaton at given beat time, and update graphics
    // uiscale is the inverse of the zoom of the view, to draw grips at constant size
    // phaselock: play resumes in phase with the cycle (see setPaused)
    void animate (double beats, float uiscale, bool phaselock);
    // beat time of the current state (frozen while paused)
    inline double time () const { return time_; }
    inline void setTime (double t) { time_ = t; }
    // progress [0 1] in the current cycle
    inline double progress () const { return progress_; }
    // value [0 1] of the motion at given fraction of the cycle (to draw timelines)
    virtual float curve (float u) const = 0;
    // fractions of the cycle where remarkable events occur (bounce, key point, peak)
    virtual std::vector<float> events () const { return std::vector<float>(); }

    // node to draw in the scene of the view
    inline Group *root () const { return root_; }
    void attachTo (Group *parent);
    inline Group *parent () const { return parent_; }

    // grips for user interaction (point given in scene coordinates)
    // (buttons are clicked, not dragged)
    enum { GRIP_NONE = -1, GRIP_MOVE = -2, GRIP_MOVER = -3, GRIP_ADD_KEY = -4, GRIP_REMOVE_KEY = -5 };
    virtual int pick (glm::vec2 p) const;
    // move grip by delta, from the stored controls (at the start of grab)
    void grab (int grip, const std::vector<glm::vec2> &stored, glm::vec2 delta);
    // highlight the grip under the cursor
    inline void hover (int grip) { hover_ = grip; }
    // emphasize the drawing (e.g. selected in the control window)
    inline void setHighlight (bool on) { highlight_ = on; }

    // accept all kind of visitors
    virtual void accept (Visitor &v);

    static constexpr double RESUME_UNSET = -1e300;

protected:
    // change loop and sync modes (switching to or from the single shot)
    void changeMode (bool loop, bool sync);
    Automaton (View::Mode m, uint64_t id);

    // update state and moving graphics according to progress_
    virtual void motion () = 0;
    // update static graphics according to controls_
    virtual void rebuild () = 0;
    // apply constraints on controls after grip was moved
    virtual void constrain (int) {}
    // position of the grip to move the whole automaton
    virtual glm::vec2 center () const;
    // control points can be hidden (e.g. when same as center)
    virtual bool gripShown (size_t) const { return true; }
    // control point marked with a border (double diamond), e.g. end of an open path
    virtual bool gripBorder (size_t) const { return false; }
    // update the graphics of grips (after motion)
    virtual void updateGrips ();

    // utility to replace a line in a group
    static LineStrip *replaceLine (Group *parent, LineStrip *line, const std::vector<glm::vec2> &path,
                                   float width, float alpha, bool loop = false);
    // utility to set the path of a line (keeping its number of points)
    static void setLine (LineStrip *line, const std::vector<glm::vec2> &path);
    // inverse of the wave function, on the rising (or falling) part
    float waveInverse (float value, bool rising) const;
    // color of the drawing of the automaton
    glm::vec4 color (float alpha) const;

    uint64_t id_;
    std::string name_;
    View::Mode mode_;
    bool enabled_;
    uint viewspace_;
    bool interactive_;
    bool paused_;
    bool pausing_;
    bool resuming_;
    double resume_at_;
    bool loop_;
    bool sync_;
    double shot_;
    bool replay_;
    double shot_from_;
    double stop_at_;
    double time_;
    double period_;
    double offset_;
    int shape_;
    bool reverse_;
    std::vector<glm::vec2> controls_;
    double progress_;
    float uiscale_;

    // scene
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
