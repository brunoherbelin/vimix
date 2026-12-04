/*
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2023 Bruno Herbelin <bruno.herbelin@gmail.com>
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
#include <glib.h>
#include <glm/ext/vector_float3.hpp>
#include <thread>
#include <vector>
#include <chrono>
#include <future>
#include <sstream>

//  GStreamer
#include <gst/gst.h>

#include <tinyxml2.h>

#include "ImageShader.h"
#include "View/DisplaysView.h"
#include "defines.h"
#include "Settings.h"
#include "Log.h"
#include "View/View.h"
#include "Toolkit/BaseToolkit.h"
#include "Toolkit/SystemToolkit.h"
#include "Visitor/SessionVisitor.h"
#include "Source/TextSource.h"
#include "Source/SessionSource.h"
#include "Source/CloneSource.h"
#include "Source/RenderSource.h"
#include "Source/MediaSource.h"
#include "Source/PatternSource.h"
#include "Source/DeviceSource.h"
#include "Source/ScreenCaptureSource.h"
#include "Source/MultiFileSource.h"
#include "Source/SplitMediaSource.h"
#include "Source/AudioSource.h"
#include "Source/StreamSource.h"
#include "Source/NetworkSource.h"
#include "Source/ShaderSource.h"
#include "Source/SrtReceiverSource.h"
#include "Source/SourceCallback.h"
#include "Source/CanvasSource.h"

#include "Canvas.h"
#include "SessionCreator.h"
#include "Player/MediaPlayer.h"
#include "ActionManager.h"
#include "Automaton/AutomatonRig.h"
#include "MixingGroup.h"
#include "FrameGrabbing.h"
#include "Visitor/BoundingBoxVisitor.h"

#include "Draft.h"
#include "Mixer.h"

#define THREADED_LOADING
std::vector< std::future<std::string> > sessionSavers_;
std::vector< std::future<Session *> > sessionLoaders_;
std::vector< std::future<Session *> > sessionImporters_;
std::vector< SessionSource * > sessionSourceToImport_;
const std::chrono::milliseconds timeout_ = std::chrono::milliseconds(4);


Mixer::Mixer() : session_(new Session), back_session_(nullptr), live_(nullptr), sessionSwapRequested_(false),
    current_view_(nullptr), busy_(false), dt_(16.f), dt__(16.f)
{
    // unsused initial empty session
    current_source_ = session_->end();
    current_source_index_ = -1;
    previous_current_source_index_ = -1;

    // initialize with a new empty session
    set( new Session );
    setView( View::MIXING );

}

void Mixer::update()
{
    // sort-of garbage collector : just wait for 1 iteration
    // before deleting the previous session: this way, the sources
    // had time to end properly
    if (garbage_.size()>0) {
        delete garbage_.back();
        garbage_.pop_back();
    }

#ifdef THREADED_LOADING
    // if there is a session importer pending
    if (!sessionImporters_.empty()) {
        // check status of loader: did it finish ?
        if (sessionImporters_.back().wait_for(timeout_) == std::future_status::ready ) {
            if (sessionImporters_.back().valid()) {
                // get the session loaded by this loader
                // NB: merge() takes ownership and deletes the session
                merge( sessionImporters_.back().get() );
            }
            // done with this session loader
            sessionImporters_.pop_back();
        }
    }

    // if there is a session loader pending
    if (!sessionLoaders_.empty()) {
        // check status of loader: did it finish ?
        if (sessionLoaders_.back().wait_for(timeout_) == std::future_status::ready ) {
            // get the session loaded by this loader
            if (sessionLoaders_.back().valid()) {
                // get the session loaded by this loader
                set( sessionLoaders_.back().get() );
            }
            // done with this session loader
            sessionLoaders_.pop_back();
            busy_ = false;
        }
    }
#endif

    // if there is a session saving pending
    if (!sessionSavers_.empty()) {
        // check status of saver: did it finish ?
        if (sessionSavers_.back().wait_for(timeout_) == std::future_status::ready ) {
            std::string filename;
            // did we get a filename in return?
            if (sessionSavers_.back().valid()) {
                filename = sessionSavers_.back().get();
            }
            // done with this session saver
            sessionSavers_.pop_back();
            if (filename.empty())
                Log::Warning("Failed to save Session.");
            // all ok
            else {
                // set session filename
                liveSession()->setFilename(filename);
                // cosmetics saved ok
                Rendering::manager().mainWindow().setTitle(SystemToolkit::filename(filename));
                Settings::application.recentSessions.push(filename);
                Log::Notify("Session '%s' saved.", filename.c_str());
            }
            busy_ = false;
        }
    }

    // if there is a session source to import (not in DRAFT mode)
    if (!sessionSourceToImport_.empty() && !Draft::manager().active()) {
        // get the session source to be imported
        SessionSource *source = sessionSourceToImport_.back();
        // merge (&delete) the session inside this session source
        merge( source );
        // done with this session source
        sessionSourceToImport_.pop_back();
    }

    // if a change of session is requested
    if (sessionSwapRequested_) {
        sessionSwapRequested_ = false;
        // sanity check
        if ( back_session_ ) {
            // swap front and back sessions
            swap();
            ++View::need_deep_update_;
            // inform new session filename
            if (session_->filename().empty()) {
                Rendering::manager().mainWindow().setTitle(Settings::application.mainwindow.name);
            } else {
                Rendering::manager().mainWindow().setTitle(SystemToolkit::filename(session_->filename()));
                Settings::application.recentSessions.push(session_->filename());
            }
        }
    }

    // if there is a source candidate for this session (not in DRAFT mode)
    if (candidate_sources_.size() > 0 && !Draft::manager().active()) {
        // the first element of the pair is the source to insert
        // NB: only make the last candidate the current source in Mixing view
        insertSource(candidate_sources_.front().first, candidate_sources_.size() > 1 ? View::INVALID : View::MIXING);

        // the second element of the pair is the source to be replaced, i.e. deleted if provided
        if (candidate_sources_.front().second != nullptr) {
            // keep previous name
            std::string previous_name = candidate_sources_.front().second->name();
            // delete previous
            deleteSource(candidate_sources_.front().second);
            // rename new source with previous name
            candidate_sources_.front().first->setName(previous_name);
            // re-calculate current source index as it was changed by the deletion and insertion
            current_source_index_ = session_->index(current_source_);
        }

        candidate_sources_.pop_front();
    }

    // compute dt
    static GTimer *timer = g_timer_new ();
    dt_ = g_timer_elapsed (timer, NULL) * 1000.0;
    g_timer_start(timer);

    // compute stabilized dt__
    dt__ = 0.05f * dt_ + 0.95f * dt__;

    // animate draft and restore of snapshot
    Draft::manager().update(dt_);
    Action::manager().update(dt_);

    // sources of a ready session execute their initial callbacks (e.g. play) in update
    bool session_was_started = liveSession()->started();

    // update live session (DRAFT and BUNDLE modes)
    if (live_)
        live_->update(dt_);

    // update session and associated sources
    // (unless already updated by the bundles in BUNDLE mode)
    if ( !bundlesUpdateSession() )
        session_->update(dt_);

    // history start can be captured after the initial callbacks
    if (session_was_started)
        Action::manager().refreshInit();

    // show in views only the sources of shown ViewSpaces
    for (auto it = session_->begin(); it != session_->end(); ++it) {
        const bool shown = viewSpaceShown( (*it)->viewSpace() );
        (*it)->setViewSpaceShown( shown );
        // hidden sources cannot be selected
        if ( !shown && selection().contains(*it) ) {
            if ( it == current_source_ )
                unsetCurrentSource();
            selection().remove(*it);
        }
    }

    // update canvases
    Canvas::manager().update(dt_);

    // grab frames to recorders & streamers
    FrameBuffer *output = liveSession()->frame();
    // tries to show canvas output if selected
    if (Settings::application.widget.preview_output > -1) {
        Settings::application.widget.preview_output = MIN( Canvas::manager().size()-1, Settings::application.widget.preview_output );
        output = Canvas::manager().at(Settings::application.widget.preview_output)->frame();
    }
    FrameGrabbing::manager().grabFrame(output, static_cast<guint64>(dt__));

    // manage sources which failed update
    if (session_->ready()) {
        // go through all failed sources
        SourceListUnique _failedsources = session_->failedSources();
        for(auto it = _failedsources.begin(); it != _failedsources.end(); ++it)  {

            // in BUNDLE mode, leave a bundle which would become empty
            // (then managed as a failed source of the parent session)
            if ( editingBundle() && session_->size() < 2 ) {
                exitAllBundles();
                break;
            }

            // intervention depends on the severity of the failure
            Source::Failure fail = (*it)->failed();

            // only deal with sources that are still attached to mixer
            if ( attached( *it ) ) {

                // RETRY: Attempt to repair failed sources
                // (can be automatically repaired without user intervention)
                if (fail == Source::FAIL_RETRY) {
                    if ( !recreateSource( *it ) ) {
                        Log::Notify("Source '%s' failed.", (*it)->name().c_str());
                        // delete failed source if could not recreate it
                        deleteSource( *it );
                    }
                }
                // Detatch CRITICAL failed sources from the mixer
                // (not deleted in the session; user can replace it)
                else if (fail == Source::FAIL_CRITICAL) {
                    detachSource( *it );
                }
                // Delete FATAL failed sources from the mixer
                // (nothing can be done by the user)
                else {
                    Log::Warning("Source '%s' failed.", (*it)->name().c_str());
                    deleteSource( *it );
                }
                // needs refresh after intervention
                ++View::need_deep_update_;
            }
            // Source failed, was detached (after FAIL_CRITICAL) and got back to state FAIL_NONE
            else if ( fail < Source::FAIL_CRITICAL ) {
                // This looks like we should try to recreate it
                if ( !recreateSource( *it ) ) {
                    Log::Warning("Source '%s' failed and could not be recovered.", (*it)->name().c_str());
                    // delete failed source if could not recreate it
                    deleteSource( *it );
                }
            }
        }
    }

    // update all views for deep update
    if (View::need_deep_update_ > 0) {
        mixing_.update(dt_);
        geometry_.update(dt_);
        layer_.update(dt_);
        appearance_.update(dt_);
        transition_.update(dt_);
        displays_.update(dt_);
        presentation_.update(dt_);
        snapshots_.update(dt_);

        // deep update was performed
        --View::need_deep_update_;
    }
    // update only current view otherwise
    else
        current_view_->update(dt_);
}

void Mixer::draw()
{
    // draw the current view in the window
    current_view_->draw();

}

// test if the file has the extension of an audio file
static bool is_audio_file(const std::string &path)
{
    static const std::vector<std::string> patterns = AUDIO_FILES_PATTERN;
    for (const std::string &p : patterns) {
        // pattern is '*.ext'
        if ( SystemToolkit::has_extension(path, p.substr(2)) )
            return true;
    }
    return false;
}

// manangement of sources
Source * Mixer::createSourceFile(const std::string &path, bool disable_hw_decoding)
{
    // ready to create a source
    Source *s = nullptr;

    // sanity check
    if ( SystemToolkit::file_exists( path ) ) {

        // test type of file by extension
        if ( SystemToolkit::has_extension(path, VIMIX_FILE_EXT ) )
        {
            // create a session source
            SessionFileSource *ss = new SessionFileSource;
            ss->load(path);
            s = ss;
        }
        else if ( is_audio_file(path) ) {
            // audio files can be used only if audio is enabled
            if ( !Settings::application.accept_audio ) {
                Log::Notify("Enable audio in Settings to use audio files.");
                return nullptr;
            }
            // create an audio source
            AudioSource *as = new AudioSource;
            as->setPath(path);
            as->play(true);
            s = as;
        }
        else {
            // (try to) create media source by default
            MediaSource *ms = new MediaSource;
            ms->mediaplayer()->setSoftwareDecodingForced(disable_hw_decoding);
            ms->setPath(path);
            ms->play(true);
            s = ms;
        }
        // propose a new name based on uri
        s->setName(SystemToolkit::base_filename(path));

        // remember as recent import
        Settings::application.recentImport.push(path);
    }
    else {
        Settings::application.recentImport.remove(path);
        Log::Notify("File '%s' does not exist.", path.c_str());
    }

    return s;
}

Source * Mixer::createSourceMultifile(const std::list<std::string> &list_files, uint fps)
{
    // ready to create a source
    Source *s = nullptr;

    if ( list_files.size() >0 ) {

        // validate the creation of a sequence from the list
        MultiFileSequence sequence(list_files);

        if ( sequence.valid() ) {

            // try to create a sequence
            MultiFileSource *mfs = new MultiFileSource;
            mfs->setSequence(sequence, fps);
            mfs->play(true);
            s = mfs;

            // propose a new name
            s->setName( SystemToolkit::base_filename( BaseToolkit::common_prefix(list_files) ) );
        }
        else {
            Log::Notify("Could not find a sequence of consecutively numbered files.");
        }
    }

    return s;
}

Source * Mixer::createSourceSplitMedia(const std::list<std::string> &list_files)
{
    // ready to create a source
    Source *s = nullptr;

    if ( list_files.size() > 1 ) {

        // create a split media source
        SplitMediaSource *sms = new SplitMediaSource;
        sms->setFiles(list_files);
        sms->play(true);
        s = sms;

        // propose a new name
        std::string name = SystemToolkit::base_filename( BaseToolkit::common_prefix(list_files) );
        s->setName( name.empty() ? SystemToolkit::base_filename(list_files.front()) : name );
    }

    return s;
}

Source * Mixer::createSourceRender(int provenance)
{
    // ready to create a source
    RenderSource *s = new RenderSource;
    s->setRenderingProvenance( (RenderSource::RenderSourceProvenance)provenance );
    s->setSession(session_);

    // propose a new name based on session name
    if ( !session_->filename().empty() )
        s->setName(SystemToolkit::base_filename(session_->filename()));
    else
        s->setName("Output");

    return s;
}

Source * Mixer::createSourceStream(const std::string &gstreamerpipeline)
{
    // ready to create a source
    GenericStreamSource *s = new GenericStreamSource;
    s->setDescription(gstreamerpipeline);

    // propose a new name based on pattern name
    s->setName( gstreamerpipeline.substr(0, gstreamerpipeline.find(" ")) );

    return s;
}

Source * Mixer::createSourcePattern(uint pattern, glm::ivec2 res)
{
    // ready to create a source
    PatternSource *s = new PatternSource;
    s->setPattern(pattern, res);

    // propose a new name based on pattern name
    std::string name = Pattern::get(pattern).label;
    name = name.substr(0, name.find(" "));
    s->setName(name);

    return s;
}

Source * Mixer::createSourceDevice(const std::string &namedevice)
{
    // ready to create a source
    DeviceSource *s = new DeviceSource;
    s->setDevice(namedevice);

    // propose a new name based on pattern name
    s->setName( namedevice.substr(0, namedevice.find(" ")) );

    return s;
}

Source * Mixer::createSourceScreen(const std::string &namewindow)
{
    // ready to create a source
    ScreenCaptureSource *s = new ScreenCaptureSource;
    s->setWindow(namewindow);

    // propose a new name based on pattern name
    if (namewindow == SCREEN_CAPTURE_SELECT)
        s->setName("Screen");
    else
        s->setName( namewindow.substr(0, namewindow.find(" ")) );

    return s;
}

Source * Mixer::createSourceNetwork(const std::string &nameconnection)
{
    // ready to create a source
    NetworkSource *s = new NetworkSource;
    s->setConnection(nameconnection);

    // propose a new name based on address
    s->setName(nameconnection);

    return s;
}

Source * Mixer::createSourceSrt(const std::string &ip, const std::string &port)
{
    // ready to create a source
    SrtReceiverSource *s = new SrtReceiverSource;
    s->setConnection(ip, port);

    // propose a new name based on address
    s->setName(s->uri());

    return s;
}

Source *Mixer::createSourceText(const std::string &contents, glm::ivec2 res)
{
    // ready to create a source
    TextSource *s = new TextSource;
    s->setContents(contents, res);

    // propose a new name based on contents
    std::string basestring = "Text";
    if (contents.size() > 1) {
        basestring = BaseToolkit::transliterate(contents);
        if (SystemToolkit::file_exists(basestring))
            basestring = SystemToolkit::base_filename(basestring);
        else {
            // NB: transliterate can return an empty text (e.g. contents made only of
            // characters it removes), in which case the default name above is kept
            std::list<std::string> lines = BaseToolkit::splitted(basestring, '\n');
            if (!lines.empty())
                basestring = lines.front();
            else
                basestring = "Text";
        }
    }
    s->setName( basestring );

    return s;
}

Source *Mixer::createSourceShader(glm::ivec2 res)
{
    ShaderSource *s = new ShaderSource;

    s->setResolution(glm::vec3(res.x, res.y, 0.f));

    // propose a new name
    s->setName("Shader");

    return s;
}

Source *Mixer::createSourceShaderFile(const std::string &path, glm::ivec2 res)
{
    if (SystemToolkit::get_text_content(path).empty()) {
        Log::Notify("File '%s' not found or not a text file.", path.c_str());
        return nullptr;
    }

    ShaderSource *s = new ShaderSource;
    s->setResolution(glm::vec3(res.x, res.y, 0.f));

    // the shader code is read from the file
    s->setProgram( FilteringProgram(SystemToolkit::base_filename(path), "", "", { }, path) );

    // propose a new name
    s->setName( SystemToolkit::base_filename(path) );

    return s;
}

Source * Mixer::createSourceGroup()
{
    SessionGroupSource *s = new SessionGroupSource;
    s->setResolution( session_->frame()->resolution() );

    // propose a new name
    s->setName("Group");

    return s;
}

CloneSource * Mixer::createSourceClone(const std::string &namesource, bool copy_attributes)
{
    // ready to create a source
    CloneSource *s = nullptr;

    // origin to clone is either the given name or the current
    SourceList::iterator origin = session_->end();
    if ( !namesource.empty() )
        origin =session_->find(namesource);
    else if (current_source_ != session_->end())
        origin = current_source_;

    // have an origin with an image, can clone it
    if (origin != session_->end() && (*origin)->hasImage()) {
        // create a source
        s = (*origin)->clone();

        // if clone operation asks to copy attributes
        if (copy_attributes) {
            // place clone next to origin
            s->group(View::MIXING)->translation_ = (*origin)->group(View::MIXING)->translation_;
            s->group(View::LAYER)->translation_  = (*origin)->group(View::LAYER)->translation_ + LAYER_STEP;
            // copy geometry (overlap)
            s->group(View::GEOMETRY)->translation_ = (*origin)->group(View::GEOMETRY)->translation_;
            s->group(View::GEOMETRY)->scale_ = (*origin)->group(View::GEOMETRY)->scale_;
            s->group(View::GEOMETRY)->rotation_ = (*origin)->group(View::GEOMETRY)->rotation_;
        }
    }

    return s;
}

void Mixer::addSource(Source *s)
{
    if (s != nullptr)
        candidate_sources_.push_back( std::make_pair(s, nullptr) );
}

void delayed_notification( Source *source )
{
    bool done = false;

    while (!done) {
        // give it a bit of time and avoid CPU overload
        std::this_thread::sleep_for(std::chrono::milliseconds(30));

        // to be safe, make sure we have a valid source
        Session *session = Mixer::manager().session();
        SourceList::iterator sit = session->find(source);
        if ( sit != session->end() ) {
            // voila! the source is valid : notify user if it's ready
            if ( (*sit)->ready() ) {
                Log::Notify("%s source %s is ready.", (*sit)->info().c_str(), (*sit)->name().c_str());
                done = true;
            }
            // do not notify if failed
            else if ( (*sit)->failed() )
                done = true;
        }
        // end loop if invalid source
        else
            done = true;
    }
}

void Mixer::insertSource(Source *s, View::Mode m)
{
    if ( s != nullptr )
    {
        // new sources appear in the first ViewSpace shown
        // (clones and pasted sources already have a ViewSpace)
        if ( !s->viewSpaceAssigned() )
            s->setViewSpace( firstShownViewSpace() );

        // avoid duplicate name
        renameSource(s);

        // Add source to Session (ignored if source already in)
        SourceList::iterator sit = session_->addSource(s); // TODO; check if needed as attached in attachSource

        // set a default depth to the new source
        layer_.setDepth(s);

        // set a default alpha to the new source
        mixing_.setAlpha(s);

        // add sources Nodes to all views
        attachSource(s);

        // new state in history manager
        Action::manager().store(s->name() + std::string(": Source inserted"));

        // Log & notification
        Log::Info("Adding source '%s'...", s->name().c_str());
        std::thread(delayed_notification, s).detach();

        // if requested to show the source in a given view
        // (known to work for View::MIXING et TRANSITION: other views untested)
        if (m != View::INVALID) {

            // switch to this view to show source created
            setView(m);
            current_view_->update(dt_);
            current_view_->centerSource(s);

            // set this new source as current
            setCurrentSource( sit );
        }
    }
}


void Mixer::replaceSource(Source *previous, Source *s)
{
    if ( previous == nullptr || s == nullptr)
        return ;

    // remember name
    std::string previous_name = previous->name();

    // remove source Nodes of previous from all views
    detachSource(previous);

    // copy all transforms
    s->group(View::MIXING)->copyTransform( previous->group(View::MIXING) );
    s->group(View::GEOMETRY)->copyTransform( previous->group(View::GEOMETRY) );
    s->group(View::LAYER)->copyTransform( previous->group(View::LAYER) );
    s->group(View::TEXTURE)->copyTransform( previous->group(View::TEXTURE) );

    // apply image processing
    SessionLoader loader( session_ );
    loader.applyImageProcessing(*s, SessionVisitor::getClipboard(previous));
    s->setImageProcessingEnabled( previous->imageProcessingEnabled() );
    s->blendingShader()->blending = previous->blendingShader()->blending;
    s->setViewSpace( previous->viewSpace() );

    // add source 's' and remove source 'previous'
    candidate_sources_.push_back( std::make_pair(s, previous) );
}


bool Mixer::recreateSource(Source *s)
{
    SessionLoader loader( session_ );
    Source *replacement = loader.recreateSource(s);

    if (replacement == nullptr)
        return false;

    // stop draft or snapshot animation of source
    Draft::manager().forget(s);
    Action::manager().forget(s);

    // remove source Nodes from all views
    detachSource(s);

    // delete source
    session_->deleteSource(s);

    // add source
    session_->addSource(replacement);

    // add sources Nodes to all views
    attachSource(replacement);

    return true;
}

void Mixer::deleteSource(Source *s)
{
    // a bundle cannot be empty
    if ( s != nullptr && editingBundle() && session_->size() < 2 ) {
        Log::Notify("Cannot delete the last source of a bundle.");
        return;
    }

    if ( s != nullptr )
    {
        // keep name for log
        std::string name = s->name();

        // stop draft or snapshot animation of source
        Draft::manager().forget(s);
        Action::manager().forget(s);

        // remove source Nodes from all views
        detachSource(s);

        // delete source
        session_->deleteSource(s);

        // log
        Log::Notify("Source '%s' deleted.", name.c_str());
    }

    // cancel transition source in TRANSITION view
    if ( current_view_ == &transition_ ) {
        // cancel attachment
        transition_.attach(nullptr);
        // revert to mixing view
        setView(View::MIXING);
    }

    // need to deeply update view to apply eventual changes
    ++View::need_deep_update_;
}


void Mixer::attachToViews(Source *s)
{
    if ( s != nullptr ) {
        // force update
        s->touch();
        // attach to views
        // (sources without image are only in Mixing view)
        mixing_.scene.ws()->attach( s->group(View::MIXING) );
        if ( s->hasImage() ) {
            geometry_.scene.ws()->attach( s->group(View::GEOMETRY) );
            layer_.scene.ws()->attach( s->group(View::LAYER) );
            appearance_.scene.ws()->attach( s->group(View::TEXTURE) );
        }
    }
}

void Mixer::detachFromViews(Source *s)
{
    if ( s != nullptr ) {
        mixing_.scene.ws()->detach( s->group(View::MIXING) );
        geometry_.scene.ws()->detach( s->group(View::GEOMETRY) );
        layer_.scene.ws()->detach( s->group(View::LAYER) );
        appearance_.scene.ws()->detach( s->group(View::TEXTURE) );
        transition_.scene.ws()->detach( s->group(View::TRANSITION) );
    }
}

void Mixer::switchViews(Session *from, Session *to)
{
    // remember current source and selection
    uint64_t current = currentSource() ? currentSource()->id() : 0;
    SourceIdList selected = ids( selection().getCopy() );
    unsetCurrentSource();
    selection().clear();

    // detach sources and mixing groups of session 'from'
    for (auto it = from->begin(); it != from->end(); ++it)
        detachFromViews(*it);
    for (auto g = from->beginMixingGroup(); g != from->endMixingGroup(); ++g)
        (*g)->attachTo(nullptr);

    // attach sources and mixing groups of session 'to'
    for (auto it = to->begin(); it != to->end(); ++it)
        attachToViews(*it);
    for (auto g = to->beginMixingGroup(); g != to->endMixingGroup(); ++g)
        (*g)->attachTo( mixing_.scene.fg() );

    // session 'to' is edited
    session_ = to;
    current_source_ = session_->end();
    current_source_index_ = -1;

    // restore selection and current source (sources with same id)
    for (auto id = selected.begin(); id != selected.end(); ++id) {
        SourceList::iterator it = session_->find(*id);
        if (it != session_->end())
            selection().add(*it);
    }
    if (current > 0)
        setCurrentSource(current);

    // needs refresh
    ++View::need_deep_update_;
}

void Mixer::setEditedSession(Session *draft)
{
    if (draft == nullptr || live_ != nullptr)
        return;

    // edit the draft session, keep the live session
    live_ = session_;
    switchViews(live_, draft);
}

void Mixer::restoreEditedSession()
{
    if (live_ == nullptr)
        return;

    // edit the live session again
    Session *draft = session_;
    switchViews(draft, live_);
    live_ = nullptr;

    // delete the draft session later
    garbage_.push_back(draft);
}

void Mixer::enterBundle(SessionGroupSource *bundle)
{
    if (Draft::manager().active() || editingDraft()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }

    // limit the number of imbricated bundles edited
    if (bundles_.size() >= MAX_BUNDLE_LEVEL) {
        Log::Notify("Cannot edit more than %d levels of bundles.", MAX_BUNDLE_LEVEL);
        return;
    }

    // only a ready bundle of the edited session can be edited
    if (bundle == nullptr || session_->find(bundle) == session_->end() || !bundle->ready()
        || bundle->failed() || bundle->session() == nullptr || bundle->session()->frame() == nullptr)
        return;

    // no transition inside a bundle
    if (current_view_ == &transition_)
        setView(View::MIXING);

    // edit the session of the bundle, keep the live session
    if (live_ == nullptr)
        live_ = session_;
    bundles_.push_back(bundle);
    switchViews(session_, bundle->session());

    Log::Info("Editing bundle '%s'.", bundle->name().c_str());
}

void Mixer::exitBundle()
{
    if (bundles_.empty())
        return;

    // edit the parent session again (live session if last bundle)
    SessionGroupSource *bundle = bundles_.back();
    bundles_.pop_back();
    switchViews(session_, bundles_.empty() ? live_ : bundles_.back()->session());
    if (bundles_.empty())
        live_ = nullptr;

    // the bundle is the current source
    setCurrentSource(bundle);
}

void Mixer::exitAllBundles()
{
    if (bundles_.empty())
        return;

    // edit the live session again
    SessionGroupSource *bundle = bundles_.front();
    bundles_.clear();
    switchViews(session_, live_);
    live_ = nullptr;

    // the outer bundle is the current source
    setCurrentSource(bundle);
}

void Mixer::fitBundle()
{
    if (bundles_.empty())
        return;

    // resize the edited bundle to cover its visible sources
    SessionGroupSource *bundle = bundles_.back();
    if ( bundle->fitToContent() ) {
        ++View::need_deep_update_;
        Action::manager().store(bundle->name() + std::string(": Resized to content"));
    }
}

bool Mixer::bundlesUpdateSession() const
{
    // a bundle updates its session only when active and playing
    // (see SessionSource::update)
    for (auto b = bundles_.begin(); b != bundles_.end(); ++b) {
        if ( !(*b)->active() || !(*b)->playing() )
            return false;
    }
    return !bundles_.empty();
}

void Mixer::attachSource(Source *s)
{
    if ( s != nullptr )
    {
        // force update
        s->touch();
        // attach to views
        // (sources without image are only in Mixing view)
        mixing_.scene.ws()->attach( s->group(View::MIXING) );
        if ( s->hasImage() ) {
            geometry_.scene.ws()->attach( s->group(View::GEOMETRY) );
            layer_.scene.ws()->attach( s->group(View::LAYER) );
            appearance_.scene.ws()->attach( s->group(View::TEXTURE) );
        }
        // attach to session
        session_->attachSource(s);
    }
}

void Mixer::detachSource(Source *s)
{
    if ( s != nullptr )
    {
        // in case it was the current source...
        if ( s == currentSource() )
            unsetCurrentSource();
        // in case it was selected..
        selection().remove(s);
        // detach from views
        mixing_.scene.ws()->detach( s->group(View::MIXING) );
        geometry_.scene.ws()->detach( s->group(View::GEOMETRY) );
        layer_.scene.ws()->detach( s->group(View::LAYER) );
        appearance_.scene.ws()->detach( s->group(View::TEXTURE) );
        transition_.scene.ws()->detach( s->group(View::TRANSITION) );
        // dettach from session
        session_->detachSource(s);
    }
}

bool Mixer::attached (Source *s) const
{
    return ( s != nullptr && s->group(View::MIXING)->refcount_ > 0 );
}

bool Mixer::concealed(Source *s)
{
    SourceList::iterator it = std::find(stash_.begin(), stash_.end(), s);
    return it != stash_.end();
}

void Mixer::conceal(Source *s)
{
    if ( !concealed(s) ) {
        // in case it was the current source...
        unsetCurrentSource();

        // in case it was selected..
        selection().remove(s);

        // store to stash
        stash_.push_front(s);

        // remove from session
        session_->removeSource(s);

        // detach from scene workspace
        detachSource(s);
    }
}

void Mixer::uncover(Source *s)
{
    SourceList::iterator it = std::find(stash_.begin(), stash_.end(), s);
    if ( it != stash_.end() ) {
        stash_.erase(it);

        attachSource(s);
        session_->addSource(s);
    }
}

void Mixer::deleteSelection()
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // operate on canvas source in Displays view
    if ( current_view_ == &displays_ ) {
        // cancel selection deletion in Displays view
        displays_.removeCurrentCanvasSelection();
        return;
    }

    // operate on session sources otherwise
    // number of sources in selection
    uint N = selection().size();
    // a bundle cannot be empty
    if ( editingBundle() && N >= session_->size() ) {
        Log::Notify("Cannot delete all the sources of a bundle.");
        return;
    }
    // ignore if selection empty
    if (N > 0) {

        // adapt Action::manager undo info depending on case
        std::ostringstream info;
        if (N > 1)
            info << N << " sources deleted";
        else
            info << selection().front()->name() << ": Deleted";

        // get clones first : this way we store the history of deletion in the right order
        SourceList selection_clones_;
        for ( auto sit = selection().begin(); sit != selection().end(); sit++ ) {
            CloneSource *clone = dynamic_cast<CloneSource *>(*sit);
            if (clone)
                selection_clones_.push_back(clone);
        }
        // delete all clones
        while ( !selection_clones_.empty() ) {
            deleteSource( selection_clones_.front());// this also removes element from selection()
            selection_clones_.pop_front();
        }
        // empty the selection
        while ( !selection().empty() )
            deleteSource( selection().front() ); // this also removes element from selection()

        Action::manager().store(info.str());
    }
}

// coordinates of automatons moved into a bundle: as SessionGroupSource::import
// (Geometry view: in the frame of the bundle; other views unchanged)
static AutomatonRig::Mapping bundleMapping (SessionGroupSource *bundle)
{
    const glm::vec2 center = glm::vec2(bundle->center());
    const float scale = bundle->scale().y;
    return [center, scale](View::Mode m, glm::vec2 p) {
        return m == View::GEOMETRY ? (p - center) / scale : p;
    };
}

void Mixer::groupSelection()
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // obvious cancel
    if (selection().empty())
        return;

    // group the current selection
    group(selection().getCopy());
}


bool Mixer::selectionCanBeGroupped () const
{
    // check that there is at least 2 sources to group
    if (selection().size() < 2)
        return false;

    // initialize the verification of the selection
    bool ret = true;
    SourceList _selected = selection().getCopy();
    // start loop on selection
    SourceList::iterator  it = selection().begin();
    float depth_first = (*it)->depth();
    for (; it != selection().end(); ++it) {

        // test if selection is contiguous in layer (i.e. not interrupted)
        SourceList::iterator inter = manager().session()->find(depth_first, (*it)->depth());
        if ( inter != manager().session()->end() && !selection().contains(*inter)){
            if ( (*inter)->visible() ) {
                // CANNOT group: there is a source in the session that
                // - is visible
                // - is between two selected sources (in depth)
                // - is not part of the selection
                ret = false;
                break;
            }
        }
        // test if the source is a clone
        CloneSource *_cs = dynamic_cast<CloneSource *>(*it);
        if (_cs != nullptr) {
            uint64_t _id_cloned = (*_cs).origin()->id();
            SourceList::const_iterator _it = std::find_if(_selected.begin(),
                                                            _selected.end(),
                                                            Source::hasId(_id_cloned));
            // CANNOT group: there is a clone selected and its origin is not selected
            if (_it == _selected.end()) {
                ret = false;
                break;
            }
        }
        // test if the selected source is cloned
        if ((*it)->cloned()) {
            SourceList _clones = (*it)->clones();
            SourceListCompare _diff = compare(_selected, _clones);
            // CANNOT group: there all clones are not included in selection
            if (_diff != SOURCELIST_SECOND_IN_FIRST){
                ret = false;
                break;
            }
        }
    }

    return ret;
}

void Mixer::groupCurrent()
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    if ( current_source_ != session_->end() ) {

        SourceList L;
        L.emplace_front( *current_source_ );

        // group the current selection
        group( L );
    }
}

void Mixer::group(SourceList sourcelist)
{
    // work on non-empty list of sources
    if (sourcelist.empty())
        return;

    // create session group where to transfer sources into
    SessionGroupSource *sessionbundle = new SessionGroupSource;

    // compute dimensions to cover all sources
    SourceList visiblelist;
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit) {
        if ( (*sit)->active() && (*sit)->visible() )
            visiblelist.push_back( *sit );
    }
    GlmToolkit::AxisAlignedBoundingBox selection_box = BoundingBoxVisitor::AABB(visiblelist,
                                                            geometry_.scene.ws(), View::GEOMETRY );
    sessionbundle->setDimensions( selection_box.scale(), selection_box.center(),
                                 session_->frame()->resolution().y );

    // prepare for new session bundle name
    std::string name;
    // prepare for depth to place the group source
    float d = sourcelist.front()->depth();

    // remember groups before emptying the session
    std::list<SourceList> allgroups = session_->getMixingGroups();
    std::list<SourceList> selectgroups;
    for (auto git = allgroups.begin(); git != allgroups.end(); ++git){
        selectgroups.push_back( intersect( *git, sourcelist));
    }

    // remember input callbacks before emptying the session
    InputCallbacks::Map tmpcallbacks = session_->inputCallbacks()->copyMap();

    // kinetics linked to the sources bundled move with them, and the
    // kinetics not linked (fields) move only if all sources are bundled
    std::set<uint64_t> ids;
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit)
        ids.insert( (*sit)->id() );
    std::list<Automaton *> kinetics = session_->automatons()->detach(ids, ids.size() == session_->size());

    // browse the list
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit) {

        // import source into group
        if ( sessionbundle->import(*sit) ) {
            // find lower depth in list
            d = MIN( (*sit)->depth(), d);
            // generate name from intials of all sources
            name += (*sit)->initials();
            // detach & remove element from list
            detachSource (*sit);
            // remove source from session
            session_->removeSource(*sit);
        }
    }

    // kinetics in the bundle (before input callbacks, which can target them)
    sessionbundle->session()->automatons()->adopt( kinetics, bundleMapping(sessionbundle) );

    // restore input callbacks
    sessionbundle->session()->inputCallbacks()->import( tmpcallbacks );

    if (sessionbundle->session()->size() > 0) {
        // recreate groups in session group
        for (auto git = selectgroups.begin(); git != selectgroups.end(); ++git)
            sessionbundle->session()->link( *git );

        // set depth at given location
        sessionbundle->group(View::LAYER)->translation_.z = d;

        // bundle in the ViewSpace of its first source
        sessionbundle->setViewSpace( sourcelist.front()->viewSpace() );

        // set alpha to full opacity
        sessionbundle->group(View::MIXING)->translation_.x = 0.f;
        sessionbundle->group(View::MIXING)->translation_.y = 0.f;

        // set geometry
        sessionbundle->group(View::GEOMETRY)->translation_ = sessionbundle->center();
        sessionbundle->group(View::GEOMETRY)->scale_ = sessionbundle->scale();
        // correct for aspect ratio done by SessionGroupSource resolution
        sessionbundle->group(View::GEOMETRY)->scale_.x = sessionbundle->group(View::GEOMETRY)->scale_.y;

        // set rendering preemptively from update() of sessionbundle
        sessionbundle->group(View::RENDERING)->translation_ = sessionbundle->group(View::GEOMETRY)->translation_;
        sessionbundle->group(View::RENDERING)->translation_.z = sessionbundle->group(View::LAYER)->translation_.z;
        sessionbundle->group(View::RENDERING)->scale_ = sessionbundle->group(View::GEOMETRY)->scale_;

        // Add source to Session (do not change View)
        session_->addSource(sessionbundle);

        // set name (avoid name duplicates)
        renameSource(sessionbundle, name);

        // Attach source to Mixer
        attachSource(sessionbundle);

        // needs to update !
        ++View::need_deep_update_;

        // avoid display issues
        current_view_->update(0.f);

        // store in action manager
        std::ostringstream info;
        info << sessionbundle->name() << ": inserted (" << sessionbundle->session()->size() << " sources group)";
        Action::manager().store(info.str());

        Log::Notify("Added %s source '%s' (group of %d sources)", sessionbundle->info().c_str(), sessionbundle->name().c_str(), sessionbundle->session()->size());

        // give the hand to the user
        Mixer::manager().setCurrentSource(sessionbundle);

    }
    else {
        delete sessionbundle;
        Log::Info("Failed to bundle selection");
    }

}

void Mixer::groupAll(bool only_active)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // obvious cancel
    if (session_->empty())
        return;

    // list all sources, depending on active flag
    SourceList sourcelist;

    // loop over sources from the current mixer session
    for(auto it = session_->begin(); it != session_->end(); ++it) {
        // if request for only active, take only active source
        if ( !only_active || (*it)->active()  )
            // add to list
            sourcelist.push_back( *it );
    }
    // if a clone was left orphan in the mixer current session, take in in the bundle
    for(auto it = session_->begin(); it != session_->end(); ++it) {
        CloneSource *cs = dynamic_cast<CloneSource*>(*it);
        if ( cs != nullptr &&
            std::find(sourcelist.begin(), sourcelist.end(), cs->origin()) == sourcelist.end() )
            sourcelist.push_back( *it );
    }

    // create session group where to transfer sources into
    SessionGroupSource *sessionbundle = new SessionGroupSource;

    // compute dimensions to cover all visible sources
    SourceList visiblelist;
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit) {
        if ( (*sit)->active() && (*sit)->visible() )
            visiblelist.push_back( *sit );
    }
    GlmToolkit::AxisAlignedBoundingBox bounding_box = BoundingBoxVisitor::AABB(
                                                    visiblelist, geometry_.scene.ws(), View::GEOMETRY);
    sessionbundle->setDimensions( bounding_box.scale(), bounding_box.center(),
                                session_->frame()->resolution().y );

    // remember groups before emptying the session
    std::list<SourceList> allgroups = session_->getMixingGroups();
    std::list<SourceList> bundlegroups;
    for (auto git = allgroups.begin(); git != allgroups.end(); ++git){
        bundlegroups.push_back( intersect( *git, sourcelist));
    }

    // remember input callbacks before emptying the session
    InputCallbacks::Map tmpcallbacks = session_->inputCallbacks()->copyMap();

    // kinetics linked to the sources bundled move with them, and the
    // kinetics not linked (fields) move only if all sources are bundled
    std::set<uint64_t> ids;
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit)
        ids.insert( (*sit)->id() );
    std::list<Automaton *> kinetics = session_->automatons()->detach(ids, ids.size() == session_->size());

    // browse the list
    for (auto sit = sourcelist.begin(); sit != sourcelist.end(); ++sit) {
        // import source into bundle
        if ( sessionbundle->import(*sit) ) {
            // detach & remove element from list
            detachSource (*sit);
            // remove source from session
            session_->removeSource(*sit);
        }
    }

    // kinetics in the bundle (before input callbacks, which can target them)
    sessionbundle->session()->automatons()->adopt( kinetics, bundleMapping(sessionbundle) );

    // restore input callbacks
    sessionbundle->session()->inputCallbacks()->import( tmpcallbacks );

    // successful creation of a session group
    if (sessionbundle->session()->size() > 0) {

        // recreate groups in session group
        for (auto git = bundlegroups.begin(); git != bundlegroups.end(); ++git)
            sessionbundle->session()->link( *git );

        // set default depth for the session-group source
        sessionbundle->group(View::LAYER)->translation_.z = LAYER_DEFAULT_DEPTH + LAYER_STEP;

        // set alpha to full opacity so that rendering is identical after swap
        sessionbundle->group(View::MIXING)->translation_.x = 0.f;
        sessionbundle->group(View::MIXING)->translation_.y = 0.f;

        // set geometry
        sessionbundle->group(View::GEOMETRY)->translation_ = sessionbundle->center();
        sessionbundle->group(View::GEOMETRY)->scale_ = sessionbundle->scale();
        // correct for aspect ratio done by SessionGroupSource resolution
        sessionbundle->group(View::GEOMETRY)->scale_.x = sessionbundle->group(View::GEOMETRY)->scale_.y;

        // set rendering preemptively from update() of sessionbundle
        sessionbundle->group(View::RENDERING)->translation_ = sessionbundle->group(View::GEOMETRY)->translation_;
        sessionbundle->group(View::RENDERING)->translation_.z = sessionbundle->group(View::LAYER)->translation_.z;
        sessionbundle->group(View::RENDERING)->scale_ = sessionbundle->group(View::GEOMETRY)->scale_;

        // name the session-group source (avoid name duplicates)
        renameSource(sessionbundle, SystemToolkit::base_filename(session_->filename()));

        // Add the session-group source in the mixer
        // NB: sessionbundle will be updated and inserted to Mixing view on next frame
        addSource(sessionbundle);

    }
    else {
        delete sessionbundle;
        Log::Info("Failed to bundle all sources");
    }
}

void Mixer::ungroupAll()
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    for (auto source_iter = session_->begin(); source_iter != session_->end(); source_iter++)
    {
        SessionGroupSource *ss = dynamic_cast< SessionGroupSource * >(*source_iter);

        if ( ss != nullptr )
            import(ss);

    }
}

void Mixer::renameSource(Source *s, const std::string &newname)
{
    if ( s != nullptr )
    {
        // tentative new name
        std::string tentativename = s->name();

        // try the given new name if valid
        if ( !newname.empty() )
            tentativename = newname;

        tentativename = BaseToolkit::uniqueName(tentativename, session_->getNameList(s->id()));

        // ok to rename
        s->setName(tentativename);
    }
}

void Mixer::setCurrentSource(SourceList::iterator it)
{
    // nothing to do if already current
    if ( current_source_ == it )
        return;

    // clear current (even if 'it' is invalid)
    unsetCurrentSource();

    // change current if 'it' is valid
    // (a source of a hidden ViewSpace cannot be current)
    if ( it != session_->end() && viewSpaceShown( (*it)->viewSpace() ) ) {

        current_source_ = it;
        current_source_index_ = session_->index(current_source_);

        // set selection for this only source if not already part of a selection
        if (!selection().contains(*current_source_))
            selection().set(*current_source_);

        // show status as current
        (*current_source_)->setMode(Source::CURRENT);

        if (current_view_ == &mixing_)
            (*current_source_)->group(View::MIXING)->update_callbacks_.push_back(new BounceScaleCallback);
        else if (current_view_ == &layer_)
            (*current_source_)->group(View::LAYER)->update_callbacks_.push_back(new BounceScaleCallback);

    }

}

Source * Mixer::findSource (Node *node)
{
    SourceList::iterator it = session_->find(node);
    if (it != session_->end())
        return *it;
    return nullptr;
}


Source * Mixer::findSource (std::string namesource)
{
    SourceList::iterator it = session_->find(namesource);
    if (it != session_->end())
        return *it;
    return nullptr;
}

Source * Mixer::findSource (uint64_t id)
{
    SourceList::iterator it = session_->find(id);
    if (it != session_->end())
        return *it;
    return nullptr;
}

SourceList Mixer::findSources (float depth_from, float depth_to)
{
    SourceList found;
    SourceList dsl = session_->getDepthSortedList();
    SourceList::iterator  it = dsl.begin();
    for (; it != dsl.end(); ++it) {
        if ( (*it)->depth() > depth_to )
            break;
        if ( (*it)->depth() >= depth_from )
            found.push_back(*it);
    }
    return found;
}

SourceList Mixer::validate (const SourceList &list)
{
    SourceList sl;
    for( auto sit = list.begin(); sit != list.end(); ++sit) {
        SourceList::iterator it = session_->find( *sit );
        if (it != session_->end())
            sl.push_back(*sit);
    }
    return sl;
}

void Mixer::setCurrentSource(uint64_t id)
{
    setCurrentSource( session_->find(id) );
}

void Mixer::setCurrentSource(Node *node)
{
    if (node!=nullptr)
        setCurrentSource( session_->find(node) );
}

void Mixer::setCurrentSource(std::string namesource)
{
    setCurrentSource( session_->find(namesource) );
}

void Mixer::setCurrentSource(Source *s)
{
    if (s!=nullptr)
        setCurrentSource( session_->find(s) );
}

Source *Mixer::sourceAtIndex (int index)
{
    SourceList::iterator s = session_->at(index);
    if (s!=session_->end())
        return *s;
    return nullptr;
}

void Mixer::setCurrentIndex(int index)
{
    setCurrentSource( session_->at(index) );
}

void Mixer::moveIndex (int current_index, int target_index)
{
    // remember ptr to current source
    Source *previous_current_source_ = currentSource();

    // change order
    session_->move(current_index, target_index);

    // restore current
    unsetCurrentSource();
    setCurrentSource(previous_current_source_);
}

void Mixer::setCurrentNext()
{
    SourceList::iterator it = current_source_;

    // next source in a shown ViewSpace (loop once at most)
    for (size_t n = 0; n < session_->size(); ++n) {

        if (it == session_->end() || ++it == session_->end())
            it = session_->begin();

        if ( viewSpaceShown( (*it)->viewSpace() ) ) {
            setCurrentSource( it );
            break;
        }
    }
}

void Mixer::setCurrentPrevious()
{
    SourceList::iterator it = current_source_;

    // previous source in a shown ViewSpace (loop once at most)
    for (size_t n = 0; n < session_->size(); ++n) {

        if (it == session_->begin())
            it = session_->end();
        --it;

        if ( viewSpaceShown( (*it)->viewSpace() ) ) {
            setCurrentSource( it );
            break;
        }
    }
}

bool Mixer::viewSpaceShown(uint v) const
{
    // ViewSpaces shown are those of the session saved
    return liveSession()->viewSpaceShown(v);
}

void Mixer::showViewSpace(uint v, bool on, bool exclusive)
{
    // exclusive: all other ViewSpaces are hidden
    if (exclusive)
        liveSession()->setViewSpaces(0);

    // NB: sources of a hidden ViewSpace are hidden and unselected in update()
    liveSession()->setViewSpaceShown(v, on);
}

void Mixer::showAllViewSpaces()
{
    liveSession()->setViewSpaces( (1u << MAX_VIEWSPACE) - 1 );
}

bool Mixer::viewSpaceOnlyShown(uint v) const
{
    return v < MAX_VIEWSPACE && liveSession()->viewSpaces() == (1u << v);
}

uint Mixer::firstShownViewSpace()
{
    for (uint v = 0; v < MAX_VIEWSPACE; ++v) {
        if ( viewSpaceShown(v) )
            return v;
    }

    // none shown: show the first one
    showViewSpace(0, true);
    return 0;
}

void Mixer::setViewSpace(Source *s, uint v)
{
    applyViewSpace(s, v);

    // automatons follow the ViewSpace of their sources
    liveSession()->automatons()->followViewSpaces();
}

void Mixer::applyViewSpace(Source *s, uint v)
{
    if (s == nullptr)
        return;

    // linked sources share the same ViewSpace
    SourceList sources;
    if (s->mixingGroup() != nullptr)
        sources = s->mixingGroup()->getCopy();
    else
        sources.push_back(s);

    for (auto it = sources.begin(); it != sources.end(); ++it) {
        (*it)->setViewSpace(v);
        // in DRAFT mode, apply to the live source too
        if ( editingDraft() ) {
            SourceList::iterator live = live_->find( (*it)->id() );
            if ( live != live_->end() )
                (*live)->setViewSpace(v);
        }
    }

}

void Mixer::setViewSpace(SourceList selection, uint v)
{
    if (selection.empty())
        return;

    for (auto it = selection.begin(); it != selection.end(); ++it)
        applyViewSpace(*it, v);

    // automatons follow the ViewSpace of their sources
    // (after all sources moved: an automaton follows if all its sources moved)
    liveSession()->automatons()->followViewSpaces();

    Action::manager().store(std::string("Assign selection to Workspace ") + std::to_string(v + 1));
}

void Mixer::unsetCurrentSource()
{
    // discard overlay for previously current source
    if ( current_source_ != session_->end() ) {

        // current source is part of a selection, just change status
        if (selection().size() > 1) {
            (*current_source_)->setMode(Source::SELECTED);
        }
        // current source is the only selected source, unselect too
        else
        {
            // remove from selection
            selection().remove( *current_source_ );
        }

        // remember previous current source index
        previous_current_source_index_ = current_source_index_;
        // deselect current source
        current_source_ = session_->end();
        current_source_index_ = -1;
    }
}

int Mixer::indexCurrentSource() const
{
    return current_source_index_;
}

int  Mixer::numSource() const
{
    return (int) session_->size();
}

Source *Mixer::currentSource()
{
    if ( current_source_ != session_->end() )
        return (*current_source_);
    else
        return nullptr;
}

Source *Mixer::previousCurrentSource()
{
    if ( previous_current_source_index_<0 )
        return nullptr;
    auto previous_source = session_->at(previous_current_source_index_);
    if ( previous_source != session_->end() )
        return (*previous_source);
    else {
        previous_current_source_index_ = -1;
        return nullptr;
    }
}

// management of view
void Mixer::setView(View::Mode m)
{
    // special case when leaving transition view
    if ( current_view_ == &transition_ ) {
        // get the session detached from the transition view and set it as current session
        // NB: detatch() can return nullptr, which is then ignored.
        Session *se = transition_.detach();
        if ( se != nullptr )
            set ( se );
        else
            Log::Info("Transition interrupted.");
    }

    // special case when leaving presentation view
    if ( current_view_ == &presentation_ && m != View::PRESENTATION )
        presentation_.leave();

    // special case when leaving snapshots view
    if ( current_view_ == &snapshots_ && m != View::SNAPSHOTS )
        snapshots_.leave();

    // no transition inside a bundle
    if ( View::isSwitchingView(m) )
        exitAllBundles();

    switch (m) {
    case View::DISPLAYS:
        current_view_ = &displays_;
        break;
    case View::TRANSITION:
        current_view_ = &transition_;
        break;
    case View::PRESENTATION:
        current_view_ = &presentation_;
        break;
    case View::SNAPSHOTS:
        current_view_ = &snapshots_;
        break;
    case View::GEOMETRY:
        current_view_ = &geometry_;
        break;
    case View::LAYER:
        current_view_ = &layer_;
        break;
    case View::TEXTURE:
        current_view_ = &appearance_;
        break;
    case View::MIXING:
    default:
        current_view_ = &mixing_;
        break;
    }

    // setttings
    Settings::application.current_view = (int) m;

    // selection might have to change
    if (session_) {
        for (auto sit = session_->begin(); sit != session_->end(); ++sit) {
            Source *s = *sit;
            if ( s != nullptr && !current_view_->canSelect( s ) ) {
                if ( s == *current_source_ )
                    unsetCurrentSource();
                Mixer::selection().remove( s );
            }
        }
    }

    // need to deeply update view to apply eventual changes
    ++View::need_deep_update_;
}

View *Mixer::view(View::Mode m)
{
    switch (m) {
    case View::DISPLAYS:
        return &displays_;
    case View::TRANSITION:
        return &transition_;
    case View::PRESENTATION:
        return &presentation_;
    case View::SNAPSHOTS:
        return &snapshots_;
    case View::GEOMETRY:
        return &geometry_;
    case View::LAYER:
        return &layer_;
    case View::TEXTURE:
        return &appearance_;
    case View::MIXING:
        return &mixing_;
    default:
        return current_view_;
    }
}

void Mixer::save(bool with_version)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
    if (!session_->filename().empty())
        saveas(session_->filename(), with_version, true);
}

void Mixer::saveas(const std::string& filename, bool with_version, bool with_thumbail)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
    if (!with_thumbail)
        session_->resetThumbnail();
    // optional copy of views config
    session_->config(View::MIXING)->copyTransform( mixing_.scene.root() );
    session_->config(View::GEOMETRY)->copyTransform( geometry_.scene.root() );
    session_->config(View::LAYER)->copyTransform( layer_.scene.root() );
    session_->config(View::TEXTURE)->copyTransform( appearance_.scene.root() );

    // save only one at a time
    if (sessionSavers_.empty()) {
        // will be busy for saving
        busy_ = true;
        // prepare argument for saving a version (if requested)
        std::string versionname;
        if (with_version)
            versionname = SystemToolkit::base_filename(filename);
        // launch a thread to save the session
        // Will be captured in the future in update()
        sessionSavers_.emplace_back( std::async(std::launch::async, Session::save, filename, session_, versionname) );
    }
}

void Mixer::load(const std::string& filename)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
    std::string sessionfile = filename;

    // given an empty filename, try to revert to recent file according to user settings
    if (filename.empty() && Settings::application.recentSessions.load_at_start
        && Settings::application.recentSessions.front_is_valid
        && Settings::application.recentSessions.filenames.size() > 0) {
        sessionfile = Settings::application.recentSessions.filenames.front();
        // do not restore views switching between sessions
        const View::Mode v = (View::Mode) Settings::application.current_view;
        setView( View::isSwitchingView(v) ? View::MIXING : v );
    }

    // ignore invalid file name
    if (!SystemToolkit::file_exists(sessionfile)) {
        if (!sessionfile.empty())
            Log::Notify("Invalid filename '%s'", sessionfile.c_str());
        return;
    }

#ifdef THREADED_LOADING
    // load only one at a time
    if (sessionLoaders_.empty()) {
        busy_ = true;
        // Start async thread for loading the session
        // Will be obtained in the future in update()
        sessionLoaders_.emplace_back( std::async(std::launch::async, Session::load, sessionfile, 0) );
    }
#else
    set( Session::load(filename) );
#endif
}

void Mixer::open(const std::string& filename, bool smooth)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
    if (smooth)
    {
        // create special SessionSource to be used for the smooth transition
        SessionFileSource *ts = new SessionFileSource;

        // open filename if specified
        if (!filename.empty())
        {
            Log::Info("\nStarting transition to session %s", filename.c_str());
            ts->load(filename);
            // propose a new name based on uri
            ts->setName(SystemToolkit::base_filename(filename));
        }

        // attach the SessionSource to the transition view
        transition_.attach(ts);

        // insert source and switch to transition view
        insertSource(ts, View::TRANSITION);

    }
    else
        load(filename);
}

void Mixer::import(const std::string& filename)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
#ifdef THREADED_LOADING
    // import only one at a time
    if (sessionImporters_.empty()) {
        // Start async thread for loading the session
        // Will be obtained in the future in update()
        sessionImporters_.emplace_back( std::async(std::launch::async, Session::load, filename, 0) );
    }
#else
    merge( Session::load(filename) );
#endif
}

void Mixer::import(SessionSource *source)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    sessionSourceToImport_.push_back( source );
}


void Mixer::merge(Session *session)
{
    if ( session == nullptr ) {
        Log::Warning("Failed to import Session.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();

    // remember groups before emptying the session
    std::list<SourceList> allgroups = session->getMixingGroups();

    // remember input callbacks before emptying the session
    InputCallbacks::Map tmpcallbacks = session->inputCallbacks()->copyMap();

    // kinetics moving with the sources
    std::list<Automaton *> kinetics = session->automatons()->detach({}, true);

    // import every sources
    std::ostringstream info;
    info << session->size() << " sources imported from " << session->filename();
    for ( Source *s = session->popSource(); s != nullptr; s = session->popSource()) {
        // avoid name duplicates
        renameSource(s);

        // Add source to Session
        session_->addSource(s);

        // Attach source to Mixer
        attachSource(s);

        // show the ViewSpace of imported source
        showViewSpace(s->viewSpace(), true);
    }

    // the imported session is now empty: delete it (this frees its frame buffers)
    // NB: has to be done before re-creating the mixing groups below, because deleting
    //     the former mixing groups resets the mixing group of the sources we just moved
    delete session;

    // recreate groups in current session_
    for (auto git = allgroups.begin(); git != allgroups.end(); ++git)
        session_->link( *git, mixing_.scene.fg() );

    // kinetics in the session (before input callbacks, which can target them)
    session_->automatons()->adopt( kinetics );

    // restore input callbacks
    session_->inputCallbacks()->import( tmpcallbacks );

    // needs to update !
    ++View::need_deep_update_;

    // avoid display issues
    current_view_->update(0.f);

    // new state in history manager
    Action::manager().store(info.str());

}

void Mixer::merge(SessionSource *source)
{
    if ( source == nullptr ) {
        Log::Warning("Failed to import Session Source.");
        return;
    }

    // detach session from SessionSource (source will fail and be deleted later)
    Session *session = source->detach();

    // kinetics moving with the sources (NB: first, they place the sources at rest)
    std::list<Automaton *> kinetics = session->automatons()->detach({}, true);
    // their coordinates are changed as the sources below (Geometry and Layer views)
    glm::vec2 depth_map(0.f, 1.f);

    // prepare Action manager info
    std::ostringstream info;
    info << source->name().c_str() << ": expanded to " << session->size() << " sources";

    // remember groups and input callbacks before emptying the session
    std::list<SourceList> allgroups;
    InputCallbacks::Map tmpcallbacks;

    // import sources of the session (if not empty)
    if ( !session->empty() ) {

        // where to put the sources imported in depth?
        float target_depth = source->depth();

        // get how much space we need from there
        SourceList dsl = session->getDepthSortedList();
        float  start_depth = dsl.front()->depth();
        float  end_depth = dsl.back()->depth();
        float  need_depth = MAX( end_depth - start_depth, LAYER_STEP);
        // depth d becomes depth_map.x + d * depth_map.y
        depth_map = glm::vec2(target_depth - start_depth / need_depth, 1.f / need_depth);

        // make room if there is not enough space
        SourceList to_be_moved = findSources(target_depth, MAX_DEPTH);
        if (!to_be_moved.empty()){
            float next_depth = to_be_moved.front()->depth();
            if ( next_depth < target_depth + need_depth) {
                SourceList::iterator  it = to_be_moved.begin();
                for (; it != to_be_moved.end(); ++it) {
                    float scale_depth = (MAX_DEPTH-(*it)->depth()) / (MAX_DEPTH-next_depth);
                    (*it)->call( new SetDepth( (*it)->depth() + scale_depth ) );
                }
            }
        }

        // remember groups before emptying the session
        allgroups = session->getMixingGroups();

        // remember input callbacks before emptying the session
        tmpcallbacks = session->inputCallbacks()->copyMap();

        // prepare for selection of imported sources
        Mixer::selection().clear();

        // import every sources
        for ( Source *s = session->popSource(); s != nullptr; s = session->popSource()) {

            // avoid name duplicates
            renameSource(s);

            // scale alpha
            s->call( new SetAlpha(s->alpha(true) * source->alpha()));

            // set depth (proportional to depth of s, adjusted by needed space)
            s->call( new SetDepth( target_depth + ( (s->depth()-start_depth)/ need_depth) ) );

            // set location
            // a. transform of node to import
            Group *sNode = s->group(View::GEOMETRY);
            glm::mat4 sTransform  = GlmToolkit::transform(sNode->translation_, sNode->rotation_, sNode->scale_);
            // b. transform of session source
            Group *sourceNode = source->group(View::GEOMETRY);
            glm::mat4 sourceTransform  = GlmToolkit::transform(sourceNode->translation_, sourceNode->rotation_, sourceNode->scale_);
            // c. combined transform of source and session source
            sourceTransform *= sTransform;
            GlmToolkit::inverse_transform(sourceTransform, sNode->translation_, sNode->rotation_, sNode->scale_);

            // Add source to Session
            session_->addSource(s);

            // Attach source to Mixer
            attachSource(s);

            // show the ViewSpace of imported source
            showViewSpace(s->viewSpace(), true);

            // Select the imported source
            Mixer::selection().add(s);
        }

        // needs to update !
        ++View::need_deep_update_;

    }

    // the detached session is now empty: delete it (this frees its frame buffers)
    // NB: has to be done before re-creating the mixing groups below, because deleting
    //     the former mixing groups resets the mixing group of the sources we just moved
    delete session;

    // recreate groups in current session_
    for (auto git = allgroups.begin(); git != allgroups.end(); ++git)
        session_->link( *git, mixing_.scene.fg() );

    // kinetics in the session (before input callbacks, which can target them)
    {
        const Group *n = source->group(View::GEOMETRY);
        const glm::mat4 T = GlmToolkit::transform(n->translation_, n->rotation_, n->scale_);
        session_->automatons()->adopt( kinetics, [T, depth_map](View::Mode m, glm::vec2 p) {
            if (m == View::GEOMETRY)
                return glm::vec2( T * glm::vec4(p, 0.f, 1.f) );
            // Layer view: (-d, -d / LAYER_PERSPECTIVE) at depth d
            if (m == View::LAYER)
                return glm::vec2( -depth_map.x + p.x * depth_map.y,
                                  -depth_map.x / LAYER_PERSPECTIVE + p.y * depth_map.y );
            return p;
        });
    }

    // restore input callbacks
    session_->inputCallbacks()->import( tmpcallbacks );

    // imported source itself should be removed
    detachSource(source);
    session_->deleteSource(source);

    // avoid display issues
    current_view_->update(0.f);
    unsetCurrentSource();

    // new state in history manager
    Action::manager().store(info.str());
}

void Mixer::swap()
{
    if (!back_session_)
        return;

    // leave DRAFT mode and finish snapshot animation on the current session
    Draft::manager().terminate();
    Action::manager().finish(false);
    // leave BUNDLE mode
    exitAllBundles();

    if (session_) {
        // clear selection
        selection().clear();
        // detatch current session's nodes from views
        for (auto source_iter = session_->begin(); source_iter != session_->end(); source_iter++)
            detachSource(*source_iter);
        // detatch session's mixing group
        for (auto group_iter = session_->beginMixingGroup(); group_iter != session_->endMixingGroup(); group_iter++)
            (*group_iter)->attachTo(nullptr);
    }

    // swap back and front
    Session *tmp = session_;
    session_ = back_session_;
    back_session_ = tmp;

    // attach new session's nodes to views
    for (auto source_iter = session_->begin(); source_iter != session_->end(); source_iter++)
        attachSource(*source_iter);

    // optional copy of views config
    mixing_.scene.root()->copyTransform( session_->config(View::MIXING) );
    geometry_.scene.root()->copyTransform( session_->config(View::GEOMETRY) );
    layer_.scene.root()->copyTransform( session_->config(View::LAYER) );
    appearance_.scene.root()->copyTransform( session_->config(View::TEXTURE) );

    // attach new session's mixing group to mixingview
    for (auto group_iter = session_->beginMixingGroup(); group_iter != session_->endMixingGroup(); group_iter++)
        (*group_iter)->attachTo( mixing_.scene.fg() );

    // set resolution
    session_->setResolution( session_->config(View::RENDERING)->scale_ );

    // adjust canvas to rewly updated framebuffer
    Canvas::manager().setInputFrameBuffer(session_->frame());

    // no current source
    current_source_ = session_->end();
    current_source_index_ = -1;

    if (back_session_) {
        // transfer fading
        session_->setFadingTarget( MAX(back_session_->fadingTarget(), session_->fadingTarget()));

        // delete back (former front session)
        garbage_.push_back(back_session_);
        back_session_ = nullptr;
    }

    // reset History manager
    Action::manager().init("Session start");

    // notification
    if (session_->filename().empty())
        Log::Info("New session ready.");
    else {
        uint N = session_->size();
        std::string numsource = ( N>0 ? std::to_string(N) : "no" ) + " source" + (N>1 ? "s" : "");
        Log::Notify("Session '%s' loaded with %s.", session_->filename().c_str(), numsource.c_str());
    }

    // needs refresh
    ++View::need_deep_update_;
}

void Mixer::close(bool smooth)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    // leave BUNDLE mode
    exitAllBundles();
    if (smooth)
    {
        // create empty SessionSource to be used for the smooth transition
        SessionFileSource *ts = new SessionFileSource;

        // insert source and switch to transition view
        insertSource(ts, View::TRANSITION);

        // attach the SessionSource to the transition view
        transition_.attach(ts);
    }
    else {
        set( new Session );

        // switch Mixing view
        setView(View::MIXING);
    }

    // closing session : filename at font in history should not be reloaded
    Settings::application.recentSessions.front_is_valid = false;
}

void Mixer::terminate()
{
    // leave DRAFT mode and finish snapshot animation
    Draft::manager().terminate();
    Action::manager().finish(false);
    // leave BUNDLE mode
    exitAllBundles();

    // wait finish saving / loading
    while (busy())
        update();

    // cancel transition
    transition_.detach();

    // leave presentation (NB: user interface is already terminated)
    if ( current_view_ == &presentation_ )
        presentation_.leave(false);
    if ( current_view_ == &snapshots_ )
        snapshots_.leave(false);

    // set for an empty session
    set(new Session);

    // update to ensure all streams are deleted (with a deadline to avoid infinite wait in case or error)
    uint deadline = 0;
    while ( !MediaPlayer::registered().empty()
           || !Stream::registered().empty()
           || ++deadline < 10)
        update();

    // all finished, we can clear the sessions
    // NB: update() calls swap(), which moves the former front session to garbage_
    //     and resets back_session_ to nullptr
    if (back_session_ != nullptr) {
        delete back_session_;
        back_session_ = nullptr;
    }

    // delete the front session (it owns the output frame buffer)
    if (session_ != nullptr) {
        delete session_;
        session_ = nullptr;
    }

    // empty the garbage collector (it is emptied one element per update())
    while ( !garbage_.empty() ) {
        delete garbage_.back();
        garbage_.pop_back();
    }
}

void Mixer::set(Session *s)
{
    if ( s == nullptr )
        return;

    // delete previous back session if needed
    if (back_session_)
        garbage_.push_back(back_session_);

    // set to new given session
    back_session_ = s;

    // swap current with given session
    sessionSwapRequested_ = true;
}

void Mixer::setResolution(glm::vec3 res)
{
    // leave BUNDLE mode
    exitAllBundles();
    if (session_) {

        // set session resolution (and of the live session in DRAFT mode)
        session_->setResolution(res);
        if (live_)
            live_->setResolution(res);

        // adjust canvas to rewly updated framebuffer
        Canvas::manager().setInputFrameBuffer(liveSession()->frame());

        ++View::need_deep_update_;
        std::ostringstream info;
        info << "Session resolution changed to " << res.x << "x" << res.y;
        Log::Info("%s", info.str().c_str());
    }
}

void Mixer::paste(const std::string& clipboard)
{
    if (Draft::manager().active()) {
        Log::Notify("Not available in Draft mode.");
        return;
    }
    tinyxml2::XMLDocument xmlDoc;
    tinyxml2::XMLElement* sourceNode = SessionLoader::firstSourceElement(clipboard, xmlDoc);
    if (sourceNode) {

        SessionLoader loader( session_ );

        for( ; sourceNode ; sourceNode = sourceNode->NextSiblingElement())
        {
            Source *s = loader.createSource(sourceNode, SessionLoader::DUPLICATE);
            if (s) {
//                // avoid name duplicates
//                renameSource(s);
//                // Add source to Session
//                session_->addSource(s);
//                // Add source to Mixer
//                attach(s);

                addSource(s);
            }
        }
    }
}


void Mixer::restore(tinyxml2::XMLElement *sessionNode, SourceList *removed)
{
    // restore the live session, and edit the same bundles after
    SourceIdList edited_bundles;
    for (auto b = bundles_.begin(); b != bundles_.end(); ++b)
        edited_bundles.push_back( (*b)->id() );
    exitAllBundles();

    //
    // source lists
    //
    // sessionsources contains list of ids of all sources currently in the session (before loading)
    SourceIdList session_sources = session_->getIdList();
//    for( auto it = sessionsources.begin(); it != sessionsources.end(); it++)
//        Log::Info("sessionsources  id %s", std::to_string(*it).c_str());

    // input callbacks are re-created by loading (if saved)
    if (sessionNode->FirstChildElement("InputCallbacks"))
        session_->inputCallbacks()->clear();

    // load history status:
    // - if a source exists, its attributes are updated, and that's all
    // - if a source does not exists (in current session), it is created inside the session
    SessionLoader loader( session_ );
    loader.load( sessionNode );

    // loaded_sources contains map of xml ids of all sources treated by loader
    std::map< uint64_t, Source* > loaded_sources = loader.getSources();

    // remove intersect of both lists (sources were updated by SessionLoader)
    for( auto lsit = loaded_sources.begin(); lsit != loaded_sources.end(); ){
        auto ssit = std::find(session_sources.begin(), session_sources.end(), (*lsit).first);
        if ( ssit != session_sources.end() ) {
            lsit = loaded_sources.erase(lsit);
            session_sources.erase(ssit);
        }
        else
            lsit++;
    }

    // remaining ids in list sessionsources : to remove (or to keep in removed list)
    while ( !session_sources.empty() ){
        Source *s = Mixer::manager().findSource( session_sources.front() );
        if (s!=nullptr && removed != nullptr)
            removed->push_back( s );
        else if (s!=nullptr) {
#ifdef ACTION_DEBUG
            Log::Info("Delete   id %s\n", std::to_string(session_sources.front() ).c_str());
#endif
            // remove the source from the mixer
            detachSource( s );
            // delete source from session
            session_->deleteSource( s );
        }
        session_sources.pop_front();
    }

    // remaining sources in list loaded_sources : to add
    for ( auto lsit = loaded_sources.begin(); lsit != loaded_sources.end(); lsit++)
    {
#ifdef ACTION_DEBUG
        Log::Info("Recreate id %s to %s\n", std::to_string((*lsit).first).c_str(), std::to_string((*lsit).second->id()).c_str());
#endif
        // attach created source
        attachSource( (*lsit).second );
    }

    //
    // mixing groups
    //

    // Get the list of mixing groups in the xml loader
    std::list< SourceList > loadergroups = loader.getMixingGroups();

    // clear all session groups
    auto group_iter = session_->beginMixingGroup();
    while ( group_iter != session_->endMixingGroup() )
        group_iter = session_->deleteMixingGroup(group_iter);

    // apply all changes creating or modifying groups in the session
    // (after this, new groups are created and existing groups are adjusted)
    for (auto group_loader_it = loadergroups.begin(); group_loader_it != loadergroups.end(); group_loader_it++)
        session_->link( *group_loader_it, view(View::MIXING)->scene.fg() );

    // edit again the bundles, if they still exist
    for (auto id = edited_bundles.begin(); id != edited_bundles.end(); ++id) {
        SessionGroupSource *bundle = dynamic_cast<SessionGroupSource *>( findSource(*id) );
        if (bundle == nullptr)
            break;
        enterBundle(bundle);
        if (bundles_.empty() || bundles_.back() != bundle)
            break;
    }

    ++View::need_deep_update_;
}
