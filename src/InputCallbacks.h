#ifndef INPUTCALLBACKS_H
#define INPUTCALLBACKS_H

#include <list>
#include <map>
#include <string>
#include <vector>

#include "Source/SourceList.h"
#include "Metronome.h"

class Session;
class SourceCallback;
class Automaton;
class AutomatonRig;

// resolve a Target in a session (see SourceList.h)
// sources of the target: the current source (front session of the Mixer only),
// a source, or the sources of a batch (empty list otherwise)
SourceList targetSources (const Target &t, Session *se);
// kinetic of the target (nullptr otherwise)
Automaton *targetKinetic (const Target &t, Session *se);
// label to describe the target to the user
std::string targetLabel (const Target &t, Session *se);

/**
 * @brief The InputCallbacks class holds the actions associated to the inputs of a Session.
 *
 * An input (a key of the keyboard, a button of a gamepad, a timer, etc.) can be assigned
 * to one or several SourceCallback applied to a Target (a Source, a batch, the current
 * source, or a kinetic). This class owns the callback models: they are deleted when removed from it.
 *
 * NB: non copyable, as it owns the SourceCallback models it holds.
 */
class InputCallbacks
{
public:

    /**
     * @brief The Assignment struct associates one input to one action on one target.
     */
    struct Assignment {
        bool active_;
        SourceCallback *model_;
        std::map<uint64_t, std::pair< SourceCallback *, SourceCallback *> > instances_;
        Target target_;
        // state of a kinetic target before the action, to revert (see kineticCall)
        int kinetic_reverse_;
        // value of the input applied to the instances (see Control::inputAnalog)
        float value_;
        Assignment() {
            active_ = false;
            value_  = 0.f;
            model_   = nullptr;
            target_  = target::Unset{};
            kinetic_reverse_ = KINETIC_NONE;
        }
        ~Assignment();
        void clear();
    };

    // all the assignments, indexed by input
    typedef std::multimap<uint, Assignment>  Map;

    /**
     * @brief The Nested struct describes an action assigned to an input inside
     * a session nested in this one, i.e. inside a bundle or a session file.
     */
    struct Nested {
        Session *session;
        std::string path;
        Target target;
        SourceCallback *callback;
        Nested() : session(nullptr), target(target::Unset{}), callback(nullptr) {}
    };

    // all the nested assignments, indexed by input
    typedef std::multimap<uint, Nested>  NestedMap;

    // NB: an InputCallbacks always belongs to a Session
    InputCallbacks(Session *parent);
    ~InputCallbacks();

    // non copyable: this class owns the callback models
    InputCallbacks(InputCallbacks const&) = delete;
    InputCallbacks& operator=(InputCallbacks const&) = delete;

    // iterate over all assignments
    inline Map::iterator begin () { return input_callbacks_.begin(); }
    inline Map::iterator end   () { return input_callbacks_.end(); }
    inline bool empty () const { return input_callbacks_.empty(); }

    // assign an action on a target to an input (takes ownership of the callback)
    void assign(uint input, Target target, SourceCallback *callback);
    // list of all the (target, action) assigned to an input
    std::list< std::pair<Target, SourceCallback*> > at(uint input);
    // remove one action
    void remove (SourceCallback *callback);
    // remove all actions of an input
    void removeAll(uint input);
    // remove all actions
    void clear ();

    // list of all inputs having at least one action
    std::list<uint> assignedInputs();
    // true if the input has at least one action in this session
    bool assigned(uint input);
    // true if the input has at least one action in a session nested in this one
    bool assignedNested(uint input);
    // true if the input has an action, either in this session or in a nested one
    bool assignedAnywhere(uint input);
    // list of all the actions assigned to an input in the nested sessions
    std::list<Nested> nested(uint input);
    // move all actions from an input to another
    void swap(uint from, uint to);
    // duplicate all actions of an input to another
    void copy(uint from, uint to);

    // list of all inputs acting on a source
    std::list<uint> inputsForSource( uint64_t id );
    // remove all actions targetting a source
    void removeSource( uint64_t id );
    // remove all actions targetting a batch (and follow the batches after it)
    void removeBatch( size_t index );
    // remove all actions targetting a kinetic
    void removeKinetic( uint64_t id );

    // Actions on a kinetic: only CALLBACK_PLAY, CALLBACK_REPLAY and CALLBACK_DISABLE apply.
    // A kinetic is not a source: the action is executed immediately (the kinetic
    // itself waits for the beat to play or pause).
    enum { KINETIC_NONE = -1, KINETIC_PLAYING = 0, KINETIC_PAUSED = 1,
           KINETIC_ENABLED = 2, KINETIC_DISABLED = 3 };
    static bool kineticAccepts( const SourceCallback *callback );
    // apply the callback to the kinetic of the rig, returns the state to revert (if bidirectional)
    // (NB: locks the rig)
    static int  kineticCall( AutomatonRig *rig, Automaton *a, const SourceCallback *callback, double beats );
    // revert the state of the kinetic (as returned by kineticCall)
    static void kineticRevert( AutomatonRig *rig, Automaton *a, int reverse );

    // get a copy of all assignments (with cloned callback models)
    Map copyMap() const;
    // NB: takes ownership of the callback models held in the map, and empties it
    void import(Map &callbacks);

    // synchronization of the actions of an input with the Metronome
    void setSynchrony(uint input, Metronome::Synchronicity sync);
    std::vector<Metronome::Synchronicity> synchrony();
    Metronome::Synchronicity synchrony(uint input);

    // Inform that something changed in the tree of sources and sessions, and that
    // the lists of nested actions have to be established again.
    static inline void touch() { ++revision_; }

private:
    // (re)build the list of nested actions, only if something changed since last time
    void updateNested();
    // recursively fill nested_callbacks_ with the actions of the sessions in the bundles
    void listNested(Session *se, const std::string &path, int level = 0);

    // the session owning these callbacks (to reach its sources, batches and kinetics)
    Session *session_;

    Map input_callbacks_;
    std::vector<Metronome::Synchronicity> input_sync_;

    // actions assigned inside the sessions nested in this one
    NestedMap nested_callbacks_;
    // revision at which nested_callbacks_ was established
    uint nested_revision_;
    // counter of changes; only ever incremented, so that comparing it is reliable
    static uint revision_;
};

#endif // INPUTCALLBACKS_H
