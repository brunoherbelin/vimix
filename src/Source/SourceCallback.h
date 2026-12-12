#ifndef SOURCECALLBACK_H
#define SOURCECALLBACK_H

#include <cmath>
#include <string>
#include <future>
#include <glm/glm.hpp>

#include <Scene/Scene.h>

class Visitor;
class Source;
class ImageProcessingShader;

/**
 * @brief The SourceCallback class defines operations on Sources that
 * are applied at each update of Source. A SourceCallback is added to
 * a source with; source->call( new SourceCallback );
 *
 * A source contains a list of SourceCallbacks. At each update(dt)
 * a source calls the update on all its SourceCallbacks.
 * The SourceCallback is created as PENDING, and becomes ACTIVE after
 * the first update call.
 * The SourceCallback is removed from the list when FINISHED.
 *
 */
class SourceCallback
{
public:

    typedef enum {
        CALLBACK_GENERIC = 0,
        CALLBACK_ALPHA,
        CALLBACK_LOOM,
        CALLBACK_GEOMETRY,
        CALLBACK_GRAB,
        CALLBACK_RESIZE,
        CALLBACK_TURN,
        CALLBACK_DEPTH,
        CALLBACK_PLAY,
        CALLBACK_PLAYSPEED,
        CALLBACK_PLAYFFWD,
        CALLBACK_SEEK,
        CALLBACK_FLAG,
        CALLBACK_REPLAY,
        CALLBACK_RESETGEO,
        CALLBACK_LOCK,
        CALLBACK_GAMMA_VALUE,
        CALLBACK_GAMMA_COLOR,
        CALLBACK_GAMMA,
        CALLBACK_BRIGHTNESS,
        CALLBACK_CONTRAST,
        CALLBACK_SATURATION,
        CALLBACK_HUE,
        CALLBACK_THRESHOLD,
        CALLBACK_INVERT,
        CALLBACK_POSTERIZE,
        CALLBACK_FILTER,
        CALLBACK_UNIFORM,
        CALLBACK_CODE,
        CALLBACK_BLENDING,
        CALLBACK_DISABLE,
        CALLBACK_INVALID
    } CallbackType;

    static SourceCallback *create(CallbackType type);

    SourceCallback(bool revert = false);
    virtual ~SourceCallback() {}

    virtual void update (Source *, float);
    virtual void multiply (float) {}
    // true if multiply() scales the action by a value (e.g. the value of a gamepad axis)
    virtual bool proportional () const { return false; }
    virtual SourceCallback *clone () const = 0;
    virtual SourceCallback *reverse (Source *) const { return nullptr; }
    virtual CallbackType type () const { return CALLBACK_GENERIC; }
    // A new callback normally supersedes every pending callback of the same type() (the
    // latest wins: a second /alpha cancels the first). SetUniform is the exception: it
    // carries the uniform NAME, so it must supersede only its OWN name and let the other
    // uniforms of the same source be set in the same frame.
    virtual bool overrides (const SourceCallback &other) const { return type() == other.type(); }
    virtual void accept (Visitor& v);

    inline void reset () { status_ = PENDING; }
    inline void finish () { status_ = FINISHED; }
    inline bool finished () const { return status_ > ACTIVE; }
    inline void delay (float milisec) { delay_ = milisec;}
    inline bool bidirectional () const { return bidirectional_;}
    inline void setBidirectional (bool on) { bidirectional_ = on; }

protected:

    typedef enum {
        PENDING = 0,
        READY,
        ACTIVE,
        FINISHED
    } state;

    state status_;
    float delay_;
    float elapsed_;
    bool bidirectional_;
};

/**
 * @brief The ValueSourceCallback class is a generic type of
 * callback which operates on a single float value of a source.
 *
 * ValueSourceCallback are practical for creating SourceCallbacks
 * that change a single attribute of a source, that can be read
 * and write on the source object.
 */
class ValueSourceCallback : public SourceCallback
{
protected:
    float duration_;
    float start_;
    float target_;

    virtual float readValue(Source *s) const = 0;
    virtual void  writeValue(Source *s, float val) = 0;

public:
    ValueSourceCallback (float v = 0.f, float ms = 0.f, bool revert = false);

    float value () const { return target_;}
    void  setValue (float v) { target_ = v; }
    float duration () const { return duration_;}
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    SourceCallback *reverse(Source *s) const override;
    void accept (Visitor& v) override;
};


class SetAlpha : public SourceCallback
{
    float duration_;
    float alpha_;
    glm::vec2 start_;
    glm::vec2 target_;

public:
    SetAlpha (float alpha = 0.f, float ms = 0.f, bool revert = false);

    float value () const { return alpha_; }
    void  setValue (float a) { alpha_ = a; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_ALPHA; }
    void accept (Visitor& v) override;
};

class Loom : public SourceCallback
{
    float speed_;
    glm::vec2 step_;
    float duration_;

public:
    Loom (float speed = 0.f, float ms = FLT_MAX);

    float value () const { return speed_; }
    void  setValue (float d) { speed_ = d; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_LOOM; }
    void accept (Visitor& v) override;
};

class Lock : public SourceCallback
{
    bool lock_;

public:
    Lock (bool on = true);

    bool value () const { return lock_;}
    void setValue (bool on) { lock_ = on;}

    void update (Source *s, float) override;
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_LOCK; }
};

class SetDepth : public SourceCallback
{
    float duration_;
    float start_;
    float target_;

public:
    SetDepth (float depth = 0.f, float ms = 0.f, bool revert = false);

    float value () const { return target_;}
    void  setValue (float d) { target_ = d; }
    float duration () const { return duration_;}
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float dt) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_DEPTH; }
    void accept (Visitor& v) override;
};

class Play : public SourceCallback
{
    class Session *session_;
    bool play_;

public:
    Play (bool on = true, Session *parentsession = nullptr, bool revert = false);

    bool value () const { return play_;}
    void setValue (bool on) { play_ = on; }

    void update (Source *s, float dt) override;
    SourceCallback *clone() const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_PLAY; }
    void accept (Visitor& v) override;
};

/**
 * @brief The Disable callback disables or enables a kinetic (see InputCallbacks::kineticCall):
 * it does nothing on a source
 */
class Disable : public SourceCallback
{
    bool disable_;

public:
    Disable (bool on = true, bool revert = false);

    bool value () const { return disable_;}
    void setValue (bool on) { disable_ = on; }

    void update (Source *s, float dt) override;
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_DISABLE; }
    void accept (Visitor& v) override;
};

class RePlay : public SourceCallback
{
public:
    RePlay();

    void update(Source *s, float dt) override;
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_REPLAY; }
};

class PlaySpeed : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    PlaySpeed (float v = 1.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_PLAYSPEED; }
};

class PlayFastForward : public SourceCallback
{
    class MediaPlayer *media_;
    uint step_;
    float duration_;
    double playspeed_;
public:
    PlayFastForward (uint seekstep = 30, float ms = FLT_MAX);

    uint  value () const { return step_; }
    void  setValue (uint s) { step_ = s; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_PLAYFFWD; }
    void accept (Visitor& v) override;
};

class Seek : public SourceCallback
{
    float target_percent_;
    glm::uint64 target_time_;

public:
    Seek (glm::uint64 target = 0, bool revert = false);
    Seek (float percent);
    Seek (int hh, int mm, int ss, int ms);

    glm::uint64 value () const { return target_time_; }
    void  setValue (glm::uint64 t) { target_time_ = t; }

    void update (Source *s, float) override;
    SourceCallback *clone() const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_SEEK; }
    void accept (Visitor& v) override;
};

class Flag : public SourceCallback
{
    int flag_index_;

public:
    Flag (int target = -1);

    int value () const { return flag_index_; }
    void  setValue (int t) { flag_index_ = t; }

    void update (Source *s, float) override;
    SourceCallback *clone() const override;
    CallbackType type () const override { return CALLBACK_FLAG; }
    void accept (Visitor& v) override;
};

class ResetGeometry : public SourceCallback
{
public:
    ResetGeometry () : SourceCallback() {}
    void update (Source *s, float dt) override;
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_RESETGEO; }
};

class SetGeometry : public SourceCallback
{
    float duration_;
    Group start_;
    Group target_;

public:
    SetGeometry (const Group *g = nullptr, float ms = 0.f, bool revert = false);

    void  getTarget (Group *g) const;
    void  setTarget (const Group *g);
    float duration () const { return duration_;}
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float dt) override;
    void multiply (float factor) override;
    SourceCallback *clone () const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_GEOMETRY; }
    void accept (Visitor& v) override;
};

class Grab : public SourceCallback
{
    glm::vec2 speed_;
    float duration_;

public:
    Grab(float dx = 0.f, float dy = 0.f, float ms = FLT_MAX);

    glm::vec2 value () const { return speed_; }
    void  setValue (glm::vec2 d) { speed_ = d; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_GRAB; }
    void accept (Visitor& v) override;
};

class Resize : public SourceCallback
{
    glm::vec2 speed_;
    float duration_;

public:
    Resize(float dx = 0.f, float dy = 0.f, float ms = FLT_MAX);

    glm::vec2 value () const { return speed_; }
    void  setValue (glm::vec2 d) { speed_ = d; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_RESIZE; }
    void accept (Visitor& v) override;
};

class Turn : public SourceCallback
{
    float speed_;
    float duration_;

public:
    Turn(float speed = 0.f, float ms = FLT_MAX);

    float value () const { return speed_; }
    void  setValue (float d) { speed_ = d; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_TURN; }
    void accept (Visitor& v) override;
};

class SetBrightness : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetBrightness (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_BRIGHTNESS; }
};

class SetContrast : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetContrast (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_CONTRAST; }
};

class SetSaturation : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetSaturation (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_SATURATION; }
};

class SetHue : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetHue (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_HUE; }
};

class SetThreshold : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetThreshold (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_THRESHOLD; }
};

class SetInvert : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetInvert (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_INVERT; }
};

class SetPosterize : public ValueSourceCallback
{
    float readValue(Source *s) const override;
    void  writeValue(Source *s, float val) override;
public:
    SetPosterize (float v = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_POSTERIZE; }
};

class SetGamma : public SourceCallback
{
    float duration_;
    glm::vec4 start_;
    glm::vec4 target_;

public:
    SetGamma (glm::vec4 g = glm::vec4(), float ms = 0.f, bool revert = false);

    glm::vec4 value () const { return target_; }
    void  setValue (glm::vec4 g) { target_ = g; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    SourceCallback *reverse(Source *s) const override;
    CallbackType type () const override { return CALLBACK_GAMMA; }
    void accept (Visitor& v) override;
};

class SetGammaValue : public SetGamma
{
public:
    SetGammaValue (float g = 0.f, float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_GAMMA_VALUE; }
};

class SetGammaColor : public SetGamma
{
public:
    SetGammaColor (glm::vec3 c = glm::vec3(1.f), float ms = 0.f, bool revert = false);
    CallbackType type () const override { return CALLBACK_GAMMA_COLOR; }
};

class SetFilter : public SourceCallback
{
    std::string target_filter_;
    std::string target_method_;
    std::string target_parameter_;
    float start_value_;
    float target_value_;
    float duration_;
    class ImageFilter *imagefilter;
    class DelayFilter *delayfilter;

public:
    SetFilter(const std::string &filter = std::string(),
              const std::string &method = std::string(),
              float value = NAN,
              float ms = 0.f);

    std::string filter() const { return target_filter_; }
    void setFilter(const std::string &f) { target_filter_ = f; }
    std::string method() const { return target_method_; }
    void setMethod(const std::string &m) { target_method_ = m; }
    float value () const { return target_value_; }
    void  setValue (float g) { target_value_ = g; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_FILTER; }
    void accept (Visitor& v) override;
};

class SetUniform : public SourceCallback
{
    std::string uniform_;
    float target_;
    float start_;
    float duration_;
    class ImageFilter *imagefilter;

public:
    SetUniform (const std::string &uniform = std::string(),
                     float value = NAN, float ms = 0.f);

    float value () const { return target_; }
    void  setValue (float g) { target_ = g; }
    float duration () const { return duration_; }
    void  setDuration (float ms) { duration_ = ms; }

    void update (Source *s, float) override;
    void multiply (float factor) override;
    bool proportional () const override { return true; }
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_UNIFORM; }
    bool overrides (const SourceCallback &other) const override;
    void accept (Visitor& v) override;
};

class SetCode : public SourceCallback
{
    std::string code_;
    std::promise<std::string> *compilation_;
    std::future<std::string>  compilation_return_;

public:
    SetCode (const std::string &code = std::string());

    const std::string &code () const { return code_; }
    void  setCode (const std::string &c) { code_ = c; }

    void update (Source *s, float) override;
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_CODE; }
    void accept (Visitor& v) override;
};

class SetBlending : public SourceCallback
{
    std::string target_method_;

public:
    SetBlending(int m = 0);
    SetBlending(const std::string &method = std::string());

    std::string method() const { return target_method_; }
    void setMethod(const std::string &m) { target_method_ = m; }

    void update (Source *s, float) override;
    SourceCallback *clone () const override;
    CallbackType type () const override { return CALLBACK_BLENDING; }
};

#endif // SOURCECALLBACK_H
