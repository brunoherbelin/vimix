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

#include "RenderingManager.h"
#include <cstddef>
#include <thread>
#include <mutex>
#include <sstream>
#include <iomanip>
#include <regex>
#include <fstream>

#include <GLFW/glfw3.h>
#if ((ULONG_MAX) != (UINT_MAX))
#define _M_X64
#endif
#include "osc/OscOutboundPacketStream.h"

#include "Log.h"
#include "Settings.h"
#include "Resource.h"
#include "Toolkit/BaseToolkit.h"
#include "Toolkit/SystemToolkit.h"
#include "Mixer.h"
#include "Source/Source.h"
#include "Source/TextSource.h"
#include "Source/MediaSource.h"
#include "Source/SplitMediaSource.h"
#include "Source/AudioSource.h"
#include "Source/StreamSource.h"
#include "Source/DeviceSource.h"
#include "Source/ScreenCaptureSource.h"
#include "Source/NetworkSource.h"
#include "Source/SrtReceiverSource.h"
#include "Source/MultiFileSource.h"
#include "Source/PatternSource.h"
#include "Source/SessionSource.h"
#include "Source/RenderSource.h"
#include "Source/CloneSource.h"
#include "Source/DraftSource.h"
#include "Source/ShaderSource.h"
#include "Source/CanvasSource.h"
#include "Player/MediaPlayer.h"
#include "Source/SourceCallback.h"
#include "Automaton/Automaton.h"
#include "Automaton/AutomatonRig.h"
#include "InputCallbacks.h"
#include "ImageProcessingShader.h"
#include "ActionManager.h"
#include "View/TransitionView.h"
#include "Toolkit/NetworkToolkit.h"
#include "UserInterfaceManager.h"
#include "Streamer.h"
#include "VideoBroadcast.h"
#include "FrameGrabbing.h"

#include "ControlManager.h"

#ifndef NDEBUG
#define CONTROL_DEBUG
#endif

#define CONTROL_OSC_MSG "OSC: "
// gamepad sticks do not rest exactly at 0 (often up to 0.1)
#define GAMEPAD_AXIS_DEADZONE 0.15f

//bool  Control::input_active[INPUT_MAX]{};
//float Control::input_values[INPUT_MAX]{};
//std::mutex Control::input_access_;

// OSC addresses sources of the live session, whatever is edited (DRAFT or BUNDLE)

// Nested name 'Bundle~Inner~Name' : returns the session where 'Name' is to be found
// (nullptr if a parent is missing or has no inner session), and sets name to 'Name'
static Session *resolveSession(std::string &name)
{
    Session *se = Mixer::manager().liveSession();
    size_t pos = name.find(OSC_NESTED_SEPARATOR);
    while (se != nullptr && pos != std::string::npos) {
        // find the parent source in the current session
        SourceList::iterator it = se->find(name.substr(0, pos));
        SessionSource *parent = it != se->end() ? dynamic_cast<SessionSource *>(*it) : nullptr;
        // continue in its inner session (bundle or session file)
        se = parent ? parent->session() : nullptr;
        name = name.substr(pos + 1);
        pos = name.find(OSC_NESTED_SEPARATOR);
    }
    return se;
}

// Nested name of a source in the live session (e.g. 'Bundle~Source'), and the session containing it
static bool liveSourcePath(Session *se, Source *s, std::string &path, Session **owner)
{
    if (se == nullptr || s == nullptr)
        return false;
    for (SourceList::iterator it = se->begin(); it != se->end(); ++it) {
        if (*it == s) {
            path = s->name();
            *owner = se;
            return true;
        }
        SessionSource *ss = dynamic_cast<SessionSource *>(*it);
        if (ss && liveSourcePath(ss->session(), s, path, owner)) {
            path = ss->name() + OSC_NESTED_SEPARATOR + path;
            return true;
        }
    }
    return false;
}

static Source *liveSource(uint64_t id)
{
    Session *se = Mixer::manager().liveSession();
    SourceList::iterator it = se->find(id);
    return it != se->end() ? *it : nullptr;
}

static Source *liveSourceAtIndex(int index)
{
    Session *se = Mixer::manager().liveSession();
    SourceList::iterator it = se->at(index);
    return it != se->end() ? *it : nullptr;
}


void Control::RequestListener::ProcessMessage( const osc::ReceivedMessage& m,
                                               const IpEndpointName& remoteEndpoint )
{
    // regular expression to check for batch
    static std::regex osc_batch_reg_exp( OSC_BATCH );
    static std::regex osc_sourceid_reg_exp( OSC_SOURCEID );

    char sender[IpEndpointName::ADDRESS_AND_PORT_STRING_LENGTH];
    remoteEndpoint.AddressAndPortAsString(sender);

    try{
        // Log manager decides to show all OSC logs or not
        Log::Osc(CONTROL_OSC_MSG "received '%s' from %s", FullMessage(m).c_str(), sender);

        // Preprocessing with Translator
        std::string address_pattern = Control::manager().translate(m.AddressPattern());

        // structured OSC address
        std::list<std::string> address = BaseToolkit::splitted(address_pattern, OSC_SEPARATOR);
        //
        // A wellformed OSC address is in the form '/vimix/target/attribute {arguments}'
        // First test: should have 3 elements and start with APP_NAME ('vimix')
        //
        if (address.size() > 2 && address.front().compare(OSC_PREFIX) == 0 ){
            // done with the first part of the OSC address
            address.pop_front();
            // next part of the OSC message is the target, after alias correction
            std::string target = Control::manager().alias( address.front() );
            // next part of the OSC message is the attribute
            address.pop_front();
            std::string attribute = address.front();

            // Log target: just print text in log window
            if ( target.compare(OSC_INFO) == 0 )
            {
                if ( attribute.compare(OSC_INFO_NOTIFY) == 0) {
                    Log::Notify(CONTROL_OSC_MSG "Received '%s' from %s", FullMessage(m).c_str(), sender);
                }
                else if ( attribute.compare(OSC_INFO_LOG) == 0) {
                    Log::Info(CONTROL_OSC_MSG "Received '%s' from %s", FullMessage(m).c_str(), sender);
                }
            }
            // Output target: concerns attributes of the rendering output
            else if ( target.compare(OSC_OUTPUT) == 0 )
            {
                if ( Control::manager().receiveOutputAttribute(attribute, m.ArgumentStream())) {
                    // send the global status
                    Control::manager().sendOutputStatus(remoteEndpoint);
                }
            }
            // Trigger target: input of the input mapping, e.g. '/vimix/!9/value'
            else if ( target.compare(0, strlen(OSC_TRIGGER), OSC_TRIGGER) == 0 )
            {
                Control::manager().receiveTriggerAttribute(target, attribute, m.ArgumentStream());
            }
            // Session target: concerns attributes of the session
            else if ( target.compare(OSC_SESSION) == 0 )
            {
                if ( Control::manager().receiveSessionAttribute(attribute, m.ArgumentStream()) ) {
                    // send the global status
                    Control::manager().sendOutputStatus(remoteEndpoint);
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                    // send the status of all batch
                    Control::manager().sendBatchStatus(remoteEndpoint);
                }
            }
            // Request stream
            else if ( target.compare(OSC_STREAM) == 0 )
            {
                Control::manager().receiveStreamAttribute(attribute, m.ArgumentStream(), sender);
            }
            // ALL sources target: apply attribute to all sources of the session
            else if ( target.compare(OSC_ALL) == 0 )
            {
                // Loop over selected sources
                for (SourceList::iterator it = Mixer::manager().liveSession()->begin(); it != Mixer::manager().liveSession()->end(); ++it) {
                    // apply attributes
                    if ( Control::manager().receiveSourceAttribute( *it, attribute, m.ArgumentStream()) && Mixer::manager().currentSource() == *it)
                        // and send back feedback if needed
                        Control::manager().sendSourceAttibutes(remoteEndpoint, m.ArgumentStream(),  OSC_CURRENT);
                }
            }
            // Selection sources target: apply attribute to all sources of the selection
            else if (target.compare(OSC_SELECTION) == 0) {
                // Loop over dynamically selected sources
                for (SourceList::iterator it = Mixer::selection().begin(); it != Mixer::selection().end(); ++it) {
                    // apply attributes
                    if ( Control::manager().receiveSourceAttribute( *it, attribute, m.ArgumentStream()) && Mixer::manager().currentSource() == *it)
                        // and send back feedback if needed
                        Control::manager().sendSourceAttibutes(remoteEndpoint, m.ArgumentStream(),  OSC_CURRENT);
                }
            }
            // Current source target: apply attribute to the current sources
            else if ( target.compare(OSC_CURRENT) == 0 )
            {
                Source *_cs = Mixer::manager().findSource(attribute.substr(1));
                int sourceid = -1;
                if ( attribute.compare(OSC_SYNC) == 0) {
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                }
                else if ( attribute.compare(OSC_NEXT) == 0) {
                    // set current to NEXT
                    Mixer::manager().setCurrentNext();
                    UserInterface::manager().setSourceInPanel(Mixer::manager().currentSource());
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                }
                else if ( attribute.compare(OSC_PREVIOUS) == 0) {
                    // set current to PREVIOUS
                    Mixer::manager().setCurrentPrevious();
                    UserInterface::manager().setSourceInPanel(Mixer::manager().currentSource());
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                }
                else if ( BaseToolkit::is_a_number( attribute.substr(1), &sourceid) ){
                    // set current to given INDEX
                    UserInterface::manager().setSourceInPanel(sourceid);
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                }
                else if ( _cs != nullptr ) {
                    // set current to given source by name
                    UserInterface::manager().setSourceInPanel(_cs);
                    // send the status of all sources
                    Control::manager().sendSourcesStatus(remoteEndpoint, m.ArgumentStream());
                }
                // all other attributes operate on current source
                else {
                    // apply attributes to current source
                    if ( Control::manager().receiveSourceAttribute( Mixer::manager().currentSource(), attribute, m.ArgumentStream()) )
                        // and send back feedback if needed
                        Control::manager().sendSourceAttibutes(remoteEndpoint, m.ArgumentStream(), OSC_CURRENT);
                }
            }
            // Batch sources target: apply attribute to all sources in the Batch
            else if ( std::regex_match(target, osc_batch_reg_exp) )
            {
                int i = 0;
                std::string num = target.substr( target.find_last_of("#") + 1);
                if ( BaseToolkit::is_a_number(num, &i)){
                    // confirmed : the target is a Player Batch (e.g. '/batch#2')
                    if ( Control::manager().receiveBatchAttribute(i, attribute, m.ArgumentStream()) ) {
                        // send batch status
                        Control::manager().sendBatchStatus(remoteEndpoint);
                    }
                }
            }
            // #ID sources target: index ('/#n' or '/n') or unique id ('/n') of source
            else if ( std::regex_match(target, osc_sourceid_reg_exp) )
            {
                std::string num = target.substr( target.find("#") == std::string::npos ? 1 : 2 );
                // special case of creating an alias for given source target
                if (attribute.compare(OSC_SOURCE_ALIAS) == 0) {
                    const char *label = nullptr;
                    m.ArgumentStream() >> label >> osc::EndMessage;
                    Control::manager().aliases_[std::string("/").append(label)] = target;
                    Log::Info(CONTROL_OSC_MSG "New alias /%s for target %s.", label, target.c_str());

                }
                // usual case, addressing the source by index or by id
                else {
                    Source *s = nullptr;
                    int i = 0;
                    uint64_t id = 0;
                    // try to interpret number as index of source
                    if ( BaseToolkit::is_a_number(num, &i) )
                        s = liveSourceAtIndex(i);
                    // otherwise try to interpret number as unique id of source
                    if ( !s && BaseToolkit::is_a_number(num, &id) )
                        s = liveSource(id);
                    if (s) {
                        // apply attributes to source
                        if ( Control::manager().receiveSourceAttribute(s, attribute, m.ArgumentStream()) )
                            // and send back feedback if needed
                            Control::manager().sendSourceAttibutes(remoteEndpoint, m.ArgumentStream(), target, s);
                    }
                    else
                        Log::Info(CONTROL_OSC_MSG "No source with index or id %s targetted by %s.", num.c_str(), sender);
                }
            }
            // General case: try to identify the target by name
            else {
                // special case of creating an alias for given source target
                if (attribute.compare(OSC_SOURCE_ALIAS) == 0) {
                    const char *label = nullptr;
                    m.ArgumentStream() >> label >> osc::EndMessage;
                    Control::manager().aliases_[std::string("/").append(label)] = target;
                    Log::Info(CONTROL_OSC_MSG "New alias /%s for target %s.", label, target.c_str());
                }
                // usual case, addressing the source by its name
                else {
                    // try to find source by given name
                    // get the session where to look for the target, possibly inside
                    // bundles or session files (e.g. '/vimix/Bundle~Source/alpha')
                    std::string name = target.substr(1);
                    Session *se = resolveSession(name);
                    Source *s = nullptr;
                    Automaton *a = nullptr;
                    if (se) {
                        // try to find source by given name
                        SourceList::iterator it = se->find(name);
                        if (it != se->end())
                            s = *it;
                        // otherwise try to find a kinetic by given name
                        else
                            a = se->automatons()->find(name);
                    }
                    // if a source with the given target name or index was found
                    if (s) {
                        // apply attributes to source
                        if ( Control::manager().receiveSourceAttribute(s, attribute, m.ArgumentStream()) )
                            // and send back feedback if needed
                            Control::manager().sendSourceAttibutes(remoteEndpoint, m.ArgumentStream(), target, s);
                    }
                    // if a kinetic with the given target name was found
                    else if (a) {
                        if ( !Control::manager().receiveKineticAttribute(a, se->automatons(), attribute, m.ArgumentStream()) )
                            Log::Info(CONTROL_OSC_MSG "Unknown attribute '%s' for kinetic %s requested by %s.", attribute.c_str(), target.c_str(), sender);
                    }
                    else
                        Log::Info(CONTROL_OSC_MSG "Unknown target '%s' requested by %s.", target.c_str(), sender);
                }
            }
        }
        else {
            Log::Info(CONTROL_OSC_MSG "Unknown osc message '%s' sent by %s.", m.AddressPattern(), sender);
        }
    }
    catch( osc::Exception& e ){
        // any parsing errors such as unexpected argument types, or
        // missing arguments get thrown as exceptions.
        Log::Info(CONTROL_OSC_MSG "Ignoring error in message '%s' from %s : %s", m.AddressPattern(), sender, e.what());
    }
}


std::string Control::RequestListener::FullMessage( const osc::ReceivedMessage& m )
{
    // build a string with the address pattern of the message
    std::ostringstream message;
    message << m.AddressPattern() << " ";

    // try to fill the string with the arguments
    std::ostringstream arguments;
    try{
        // loop over all arguments
        osc::ReceivedMessage::const_iterator arg = m.ArgumentsBegin();
        while (arg != m.ArgumentsEnd()) {
            if( arg->IsBool() ){
                bool a = (arg)->AsBoolUnchecked();
                message << (a ? "T" : "F");
            }
            else if( arg->IsInt32() ){
                int a = (arg)->AsInt32Unchecked();
                message << "i";
                arguments << " " << a;
            }
            else if( arg->IsFloat() ){
                float a = (arg)->AsFloatUnchecked();
                message << "f";
                arguments << " " << std::fixed << std::setprecision(2) << a;
            }
            else if( arg->IsString() ){
                const char *a = (arg)->AsStringUnchecked();
                message << "s";
                arguments << " " << a;
            }
            else if (arg->IsNil()) {
                message << "N";
            }
            arg++;
        }
    }
    catch( osc::Exception& e ){
        // any parsing errors such as unexpected argument types, or
        // missing arguments get thrown as exceptions.
        Log::Info(CONTROL_OSC_MSG "Ignoring error in message '%s': %s", m.AddressPattern(), e.what());
    }

    // append list of arguments to the message string
    message << arguments.str();

    // returns the full message
    return message.str();
}


Control::Control() : receiver_(nullptr)
{
    // all inputs start at value 0 (off, or centered for gamepad sticks)
    // NB: timers have value 1 (never set otherwise)
    for (size_t i = 0; i < INPUT_MAX; ++i) {
        input_active[i] = false;
        input_values[i] = (i >= INPUT_TIMER_FIRST && i <= INPUT_TIMER_LAST) ? 1.f : 0.f;
    }
}

Control::~Control()
{
    terminate();
}

std::string Control::alias (std::string target)
{
    auto it_alias  = aliases_.find(target);
    if ( it_alias != aliases_.end() )
        return it_alias->second;
    else
        return target;
}

std::string Control::translate (std::string addresspattern)
{
    // First try exact match
    auto it_translation  = translation_.find(addresspattern);
    if ( it_translation != translation_.end() ){
        Log::Osc(CONTROL_OSC_MSG "translated '%s' from '%s'", addresspattern.c_str(), it_translation->second.c_str());
        return it_translation->second;
    }

    // Try partial matches
    // Find the longest matching substring in the translation map
    std::string best_match_from;
    std::string best_match_to;
    size_t best_match_pos = std::string::npos;

    for (const auto& translation : translation_) {
        const std::string& from = translation.first;
        const std::string& to = translation.second;

        // Find if this translation pattern exists anywhere in the address
        size_t pos = addresspattern.find(from);
        if (pos != std::string::npos) {
            // Keep the longest matching substring
            // In case of same length, prefer the one that appears first
            if (from.size() > best_match_from.size() ||
                (from.size() == best_match_from.size() && pos < best_match_pos)) {
                best_match_from = from;
                best_match_to = to;
                best_match_pos = pos;
            }
        }
    }

    // If we found a partial match, apply it
    if (!best_match_from.empty()) {
        // Replace the first occurrence and keep the rest
        std::string result = addresspattern;
        result.replace(best_match_pos, best_match_from.size(), best_match_to);
        Log::Osc(CONTROL_OSC_MSG "translated '%s' to '%s'", addresspattern.c_str(), result.c_str());
        return result;
    }

    // No match found, return original
    return addresspattern;
}

void Control::loadOscConfig()
{
    // reset translations
    translation_.clear();

    // load osc config file
    tinyxml2::XMLDocument xmlDoc;
    tinyxml2::XMLError eResult = xmlDoc.LoadFile(Settings::application.control.osc_filename.c_str());

    // the only reason to return false is if the file does not exist or is empty
    if (eResult == tinyxml2::XML_ERROR_FILE_NOT_FOUND
      | eResult == tinyxml2::XML_ERROR_FILE_COULD_NOT_BE_OPENED
      | eResult == tinyxml2::XML_ERROR_FILE_READ_ERROR
      | eResult == tinyxml2::XML_ERROR_EMPTY_DOCUMENT )
        resetOscConfig();

    // found the file, could open and read it
    else if (eResult != tinyxml2::XML_SUCCESS)
        Log::Warning(CONTROL_OSC_MSG "Error while parsing Translator: %s", xmlDoc.ErrorIDToName(eResult));

    // no XML parsing error
    else {
        // parse all entries 'osc'
        tinyxml2::XMLElement* osc = xmlDoc.FirstChildElement("osc");
        for( ; osc ; osc=osc->NextSiblingElement())  {
            // get the 'from' entry
            tinyxml2::XMLElement* from = osc->FirstChildElement("from");
            if (from) {
                const char *str_from = from->GetText();
                if (str_from) {
                    // get the 'to' entry
                    tinyxml2::XMLElement* to = osc->FirstChildElement("to");
                    if (to) {
                        const char *str_to = to->GetText();
                        // if could get both; add to translator
                        if (str_to)
                            translation_[str_from] = str_to;
                    }
                }
            }
        }
    }

    Log::Info(CONTROL_OSC_MSG "Loaded %d translation%s.", translation_.size(), translation_.size()>1?"s":"");
}

void Control::resetOscConfig()
{
    // generate a template xml translation dictionary
    tinyxml2::XMLDocument xmlDoc;
    tinyxml2::XMLDeclaration *pDec = xmlDoc.NewDeclaration();
    xmlDoc.InsertFirstChild(pDec);
    tinyxml2::XMLComment *pComment = xmlDoc.NewComment("The OSC translator converts OSC address patterns into other ones.\n"
                                                       "Complete the dictionary by adding as many <osc> translations as you want.\n"
                                                       "Each <osc> should contain a <from> pattern to translate into a <to> pattern.\n"
                                                       "More at https://github.com/brunoherbelin/vimix/wiki/Open-Sound-Control-API.");
    xmlDoc.InsertEndChild(pComment);
    tinyxml2::XMLElement *from = xmlDoc.NewElement( "from" );
    from->InsertFirstChild( xmlDoc.NewText("/example/osc/message") );
    tinyxml2::XMLElement *to = xmlDoc.NewElement( "to" );
    to->InsertFirstChild( xmlDoc.NewText("/vimix/info/log") );
    tinyxml2::XMLElement *osc = xmlDoc.NewElement("osc");
    osc->InsertEndChild(from);
    osc->InsertEndChild(to);
    xmlDoc.InsertEndChild(osc);

    // save xml in osc config file
    xmlDoc.SaveFile(Settings::application.control.osc_filename.c_str());

    // reset and fill translation with default example
    translation_.clear();
    translation_["/example/osc/message"] = "/vimix/info/log";
}

void Control::loadGamepadMappings()
{
    // Load gamepad mappings from embedded SDL GameControllerDB resource
    // The database contains mappings for 697+ gamepads on Linux
    std::string mappings = Resource::getText("gamecontrollerdb.txt");

    // Check if user has specified a custom mapping file
    if (!Settings::application.gamepad_mapping_filename.empty()) {
        // Check if the path is valid and file exists
        std::string custom_path = Settings::application.gamepad_mapping_filename;

        // Handle relative paths: expand ~ to home directory
        if (!custom_path.empty() && custom_path[0] == '~') {
            custom_path = SystemToolkit::home_path() + custom_path.substr(1);
        }

        if (SystemToolkit::file_exists(custom_path)) {
            // Read the file content
            std::ifstream file(custom_path);
            if (file.is_open()) {
                std::string custom_mappings;
                std::string line;
                int line_count = 0;

                // Read entire file
                while (std::getline(file, line)) {
                    if (line.empty())
                        continue;
                    custom_mappings += line + "\n";
                    line_count++;
                }
                file.close();

                // Validate content: should have at least one line
                if (!custom_mappings.empty() && line_count > 0) {
                    // Replace embedded mappings with custom file content
                    mappings = custom_mappings;
                    Log::Info("Control: Loaded custom gamepad mapping file '%s' (%d lines).",
                             custom_path.c_str(), line_count);
                } else {
                    Log::Warning("Control: Custom gamepad mapping file '%s' is empty.",
                                custom_path.c_str());
                }
            } else {
                Log::Warning("Control: Could not open custom gamepad mapping file '%s'.",
                            custom_path.c_str());
            }
        } else {
            Log::Warning("Control: Custom gamepad mapping file '%s' does not exist.",
                        custom_path.c_str());
        }
    }

    if (!mappings.empty()) {
        // glfwUpdateGamepadMappings handles the full gamecontrollerdb.txt format
        // including comments, empty lines, and filters by platform automatically
        if (glfwUpdateGamepadMappings(mappings.c_str()) == GLFW_TRUE) {
            if (!Settings::application.gamepad_mapping_filename.empty()) {
                Log::Info("Control: Applied gamepad mappings from custom database.");
            } else {
                Log::Info("Control: Applied gamepad mappings from embedded database.");
            }
        } else {
            Log::Warning("Control: Failed to load gamepad mappings.");
        }
    } else {
        // Fallback: if resource loading fails
        Log::Warning("Control: No gamepad mappings available, gamepad support will be limited.");
    }
}

bool Control::init()
{
    //
    // terminate before init (allows calling init() multiple times)
    //
    terminate();

    //
    // load OSC Translator
    //
    loadOscConfig();

    //
    // load Gamepad mappings
    //
    loadGamepadMappings();

    //
    // launch OSC listener
    //
    try {
        // try to create listenning socket
        // through exception runtime if fails
        receiver_ = new UdpListeningReceiveSocket( IpEndpointName( IpEndpointName::ANY_ADDRESS,
                                                                   Settings::application.control.osc_port_receive ), &listener_ );
        // listen for answers in a separate thread
        std::thread(listen).detach();

        // inform user
        IpEndpointName ip = receiver_->LocalEndpointFor( IpEndpointName( NetworkToolkit::hostname().c_str(),
                                                                         Settings::application.control.osc_port_receive ));
        static char *addresseip = (char *)malloc(IpEndpointName::ADDRESS_AND_PORT_STRING_LENGTH);
        ip.AddressAndPortAsString(addresseip);
        Log::Info(CONTROL_OSC_MSG "Listening to UDP messages sent to %s", addresseip);
    }
    catch (const std::runtime_error &e) {
        // arg, the receiver could not be initialized
        // (often because the port was not available)
        receiver_ = nullptr;
        Log::Warning(CONTROL_OSC_MSG "The port %d is already used by another program; %s", Settings::application.control.osc_port_receive, e.what());
    }

    return receiver_ != nullptr;
}

void Control::readGamepad(int glfw_id, uint first_button, uint first_axis)
{
    const int num_buttons = INPUT_GAMEPAD_1_LAST_BUTTON - INPUT_GAMEPAD_1_FIRST_BUTTON + 1;
    const int num_axis    = INPUT_GAMEPAD_1_LAST_AXIS - INPUT_GAMEPAD_1_FIRST_AXIS + 1;

    // read the gamepad state, in the standard layout of gamepads (see loadGamepadMappings)
    GLFWgamepadstate state;
    const bool present = glfwJoystickPresent(glfw_id) == GLFW_TRUE &&
                         glfwJoystickIsGamepad(glfw_id) == GLFW_TRUE &&
                         glfwGetGamepadState(glfw_id, &state) == GLFW_TRUE;

    input_access_.lock();

    // buttons, in the order of GLFW gamepad buttons (A, B, X, Y, bumpers, etc.)
    for (int b = 0; b < num_buttons; ++b) {
        const bool pressed = present && b <= GLFW_GAMEPAD_BUTTON_LAST && state.buttons[b] == GLFW_PRESS;
        input_active[first_button + b] = pressed;
        input_values[first_button + b] = pressed ? 1.f : 0.f;
    }

    // axis, in the order of the input mapping: LX, LY, L2, RX, RY, R2
    static const int glfw_axis[] = { GLFW_GAMEPAD_AXIS_LEFT_X,  GLFW_GAMEPAD_AXIS_LEFT_Y,  GLFW_GAMEPAD_AXIS_LEFT_TRIGGER,
                                     GLFW_GAMEPAD_AXIS_RIGHT_X, GLFW_GAMEPAD_AXIS_RIGHT_Y, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER };
    for (int a = 0; a < num_axis; ++a) {
        float v = 0.f;
        if (present) {
            v = state.axes[ glfw_axis[a] ];
            // triggers range from -1 (released) to 1 (pressed): use range [0 1]
            if ( glfw_axis[a] == GLFW_GAMEPAD_AXIS_LEFT_TRIGGER || glfw_axis[a] == GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER )
                v = (v + 1.f) * 0.5f;
        }
        // active out of the dead zone, with value rescaled to start from 0 at its limit
        const float av = ABS(v);
        input_active[first_axis + a] = av > GAMEPAD_AXIS_DEADZONE;
        input_values[first_axis + a] = av > GAMEPAD_AXIS_DEADZONE ?
                    SIGN(v) * (av - GAMEPAD_AXIS_DEADZONE) / (1.f - GAMEPAD_AXIS_DEADZONE) : 0.f;
    }

    input_access_.unlock();
}

void Control::update()
{
    // read both gamepads
    readGamepad(Settings::application.gamepad_1_id, INPUT_GAMEPAD_1_FIRST_BUTTON, INPUT_GAMEPAD_1_FIRST_AXIS);
    readGamepad(Settings::application.gamepad_2_id, INPUT_GAMEPAD_2_FIRST_BUTTON, INPUT_GAMEPAD_2_FIRST_AXIS);

    // React to metronome
    uint p = (uint) Metronome::manager().phase();
    static uint prev_p = UINT_MAX;
    input_access_.lock();
    if (prev_p != p) {
        input_active[INPUT_TIMER_FIRST + (prev_p > MAX_BEAT ? 0 : prev_p) ] = false;
        input_active[INPUT_TIMER_FIRST + p] = true;
        prev_p = p;
    }
    input_access_.unlock();

}

void Control::listen()
{
    if (Control::manager().receiver_)
        Control::manager().receiver_->Run();

    Control::manager().receiver_end_.notify_all();
}

void Control::terminate()
{
    if ( receiver_ != nullptr ) {

        // request termination of receiver
        receiver_->AsynchronousBreak();

        // wait for the receiver_end_ notification
        std::mutex mtx;
        std::unique_lock<std::mutex> lck(mtx);
        // if waited more than 2 seconds, its dead :(
        if ( receiver_end_.wait_for(lck,std::chrono::seconds(2)) == std::cv_status::timeout)
            Log::Warning(CONTROL_OSC_MSG "Failed to terminate; try again.");

        // delete receiver and ready to initialize
        delete receiver_;
        receiver_ = nullptr;
    }

}


bool Control::receiveOutputAttribute(const std::string &attribute,
                       osc::ReceivedMessageArgumentStream arguments)
{
    bool need_feedback = false;

    try {
        if ( attribute.compare(OSC_SYNC) == 0) {
            need_feedback = true;
        }
        /// e.g. '/vimix/output/enable' or '/vimix/output/enable 1.0' or '/vimix/output/enable 0.0'
        else if ( attribute.compare(OSC_OUTPUT_ENABLE) == 0) {
            float on = 1.f;
            if ( !arguments.Eos()) {
                arguments >> on >> osc::EndMessage;
            }
            Settings::application.render.disabled = on < 0.5f;
        }
        /// e.g. '/vimix/output/disable' or '/vimix/output/disable 1.0' or '/vimix/output/disable 0.0'
        else if ( attribute.compare(OSC_OUTPUT_DISABLE) == 0) {
            float on = 1.f;
            if ( !arguments.Eos()) {
                arguments >> on >> osc::EndMessage;
            }
            Settings::application.render.disabled = on > 0.5f;
        }
        /// e.g. '/vimix/output/fading f 0.2' or '/vimix/output/fading ff 1.0 300.f'
        else if ( attribute.compare(OSC_OUTPUT_FADING) == 0) {
            float f = 0.f, d = 0.f;
            // first argument is fading value
            arguments >> f;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            // if a second argument is given, it is a duration
            else
                arguments >> d >> osc::EndMessage;
            Mixer::manager().liveSession()->setFadingTarget(f, d);
        }
        /// e.g. '/vimix/output/fadein' or '/vimix/output/fadein f 300.f'
        else if ( attribute.compare(OSC_OUTPUT_FADE_IN) == 0) {
            float f = 0.f;
            // if argument is given, it is a duration
            if (!arguments.Eos())
                arguments >> f >> osc::EndMessage;
            Mixer::manager().liveSession()->setFadingTarget( Mixer::manager().liveSession()->fading() - f * 0.01);
            need_feedback = true;
        }
        else if ( attribute.compare(OSC_OUTPUT_FADE_OUT) == 0) {
            float f = 0.f;
            // if argument is given, it is a duration
            if (!arguments.Eos())
                arguments >> f >> osc::EndMessage;
            Mixer::manager().liveSession()->setFadingTarget( Mixer::manager().liveSession()->fading() + f * 0.01);
            need_feedback = true;
        }
        else if ( attribute.compare(OSC_OUTPUT_SRT_START) == 0) {
            float f = (float) Settings::application.broadcast_port;
            // if argument is given, it is the connection port
            if (!arguments.Eos())
                arguments >> f >> osc::EndMessage;
            Outputs::manager().start( new VideoBroadcast((int) f));
        }
        else if ( attribute.compare(OSC_OUTPUT_SRT_STOP) == 0) {
            Outputs::manager().stop(FrameGrabber::GRABBER_BROADCAST);
        }
        // inform of invalid attribute name
        else {
            Log::Info(CONTROL_OSC_MSG "Unknown attribute '%s' for target 'output'", attribute.c_str());
        }

    }
    catch (osc::MissingArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Missing argument for attribute '%s' for target 'output'", attribute.c_str());
    }
    catch (osc::ExcessArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Too many arguments for attribute '%s' for target 'output'", attribute.c_str());
    }
    catch (osc::WrongArgumentTypeException &e) {
        Log::Info(CONTROL_OSC_MSG "Invalid argument for attribute '%s' for target 'output'", attribute.c_str());
    }

    return need_feedback;
}

bool Control::receiveSourceAttribute(Source *target, const std::string &attribute,
                       osc::ReceivedMessageArgumentStream arguments)
{
    bool send_feedback = false;

    if (target == nullptr)
        return send_feedback;

    try {
        /// e.g. '/vimix/#0/rename s toto'
        if (attribute.compare(OSC_SOURCE_RENAME) == 0) {
            const char *label = nullptr;
            arguments >> label >> osc::EndMessage;
            Mixer::manager().renameSource(target, label);
        }
        /// e.g. '/vimix/current/play' or '/vimix/current/play f 1' or '/vimix/current/play f 0'
        else if ( attribute.compare(OSC_SOURCE_PLAY) == 0) {
            float on = 1.f;
            if ( !arguments.Eos()) {
                arguments >> on >> osc::EndMessage;
            }
            target->call( new Play(on > 0.5f) );
        }
        /// e.g. '/vimix/current/pause' or '/vimix/current/pause f 1' or '/vimix/current/pause f 0'
        else if ( attribute.compare(OSC_SOURCE_PAUSE) == 0) {
            float on = 1.f;
            if ( !arguments.Eos()) {
                arguments >> on >> osc::EndMessage;
            }
            target->call( new Play(on < 0.5f) );
        }
        /// e.g. '/vimix/current/replay'
        else if ( attribute.compare(OSC_SOURCE_REPLAY) == 0) {
            target->call( new RePlay() );
        }
        /// e.g. '/vimix/current/reload'
        else if ( attribute.compare(OSC_SOURCE_RELOAD) == 0) {
            target->reload();
        }
        /// e.g. '/vimix/current/alpha f 0.3'
        else if ( attribute.compare(OSC_SOURCE_LOCK) == 0) {
            float x = 1.f;
            arguments >> x >> osc::EndMessage;
            target->call( new Lock(x > 0.5f ? true : false) );
        }
        /// e.g. '/vimix/current/alpha f 0.3'
        else if ( attribute.compare(OSC_SOURCE_ALPHA) == 0) {
            float x = 0.f, t = 0.f;
            arguments >> x;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetAlpha(x, t), true );
        }
        /// e.g. '/vimix/current/alpha f 0.3'
        else if ( attribute.compare(OSC_SOURCE_LOOM) == 0) {
            float x = 0.f, t = 0.f;
            arguments >> x;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new Loom(x, t) );
            // this will require to send feedback status about source
            send_feedback = true;
        }
        /// e.g. '/vimix/current/transparency f 0.7'
        else if ( attribute.compare(OSC_SOURCE_TRANSPARENCY) == 0) {
            float x = 0.f, t = 0.f;
            arguments >> x;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetAlpha(1.f - x, t), true );
        }
        /// e.g. '/vimix/current/depth f 5.0'
        else if ( attribute.compare(OSC_SOURCE_DEPTH) == 0) {
            float x = 0.f, t = 0.f;
            arguments >> x;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetDepth(x, t), true );
        }
        /// e.g. '/vimix/current/grab ff 10.0 2.2'
        else if ( attribute.compare(OSC_SOURCE_GRAB) == 0) {
            float x = 0.f, y = 0.f, t = 0.f;
            try {
                arguments >> x;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            try {
                arguments >> y;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new Grab( x, y, t) );
        }
        /// e.g. '/vimix/current/position ff 10.0 2.2'
        else if ( attribute.compare(OSC_SOURCE_POSITION) == 0) {
            Group transform;
            transform.copyTransform(target->group(View::GEOMETRY));
            try {
                float val = 0.f;
                arguments >> val;
                transform.translation_.x = val;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            try {
                float val = 0.f;
                arguments >> val;
                transform.translation_.y = val;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            float t = 0.f;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetGeometry( &transform, t), true );
        }
        /// e.g. '/vimix/current/corner ffffffff -1 -1 -1 +1 +1 -1 +1 +1'
        /// 1. Lower left  (-1 -1)
        /// 2. Upper left  (-1 +1)
        /// 3. Lower right (+1 -1)
        /// 4. Upper right (+1 +1)
        else if (attribute.compare(OSC_SOURCE_CORNER) == 0) {
            // read 8 float values
            float corners[8] = {0.f};
            for (size_t i = 0; i < 8; ++i) {
                try {
                    float val = 0.f;
                    arguments >> val;
                    corners[i] = val;
                } catch (osc::WrongArgumentTypeException &) {
                }
            }
            // convert to data_ matrix format
            Group transform;
            transform.copyTransform(target->group(View::GEOMETRY));
            transform.data_[0].x = corners[0] + 1.f;
            transform.data_[0].y = corners[1] + 1.f;
            transform.data_[1].x = corners[2] + 1.f;
            transform.data_[1].y = corners[3] - 1.f;
            transform.data_[2].x = corners[4] - 1.f;
            transform.data_[2].y = corners[5] + 1.f;
            transform.data_[3].x = corners[6] - 1.f;
            transform.data_[3].y = corners[7] - 1.f;
            // duration argument
            float t = 0.f;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetGeometry( &transform, t), true );
        }
        /// e.g. '/vimix/current/resize ff 10.0 2.2'
        else if ( attribute.compare(OSC_SOURCE_RESIZE) == 0) {
            float x = 0.f, y = 0.f, t = 0.f;
            try {
                arguments >> x;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            try {
                arguments >> y;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new Resize( x, y, t) );
        }
        /// e.g. '/vimix/current/size ff 1.0 2.2'
        else if ( attribute.compare(OSC_SOURCE_SIZE) == 0) {
            Group transform;
            transform.copyTransform(target->group(View::GEOMETRY));
            try {
                float val = 0.f;
                arguments >> val;
                transform.scale_.x = val;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            try {
                float val = 0.f;
                arguments >> val;
                transform.scale_.y = val;
            }
            catch (osc::WrongArgumentTypeException &) {
            }
            float t = 0.f;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetGeometry( &transform, t), true );
        }
        /// e.g. '/vimix/current/turn f 1.0'
        else if ( attribute.compare(OSC_SOURCE_TURN) == 0) {
            float x = 0.f, t = 0.f;
            arguments >> x;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new Turn( x, t) );
        }
        /// e.g. '/vimix/current/angle f 3.1416'
        else if ( attribute.compare(OSC_SOURCE_ANGLE) == 0) {
            float a = 0.f, t = 0.f;
            arguments >> a;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            Group transform;
            transform.copyTransform(target->group(View::GEOMETRY));
            transform.rotation_.z = a;
            target->call( new SetGeometry( &transform, t), true );
        }
        /// e.g. '/vimix/current/reset'
        else if ( attribute.compare(OSC_SOURCE_RESET) == 0) {
            target->call( new ResetGeometry(), true );
        }
        /// e.g. '/vimix/current/brightness f 0.0'
        else if ( attribute.compare(OSC_SOURCE_BRIGHTNESS) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetBrightness( val, t ), true );
        }
        /// e.g. '/vimix/current/contrast f 0.0'
        else if ( attribute.compare(OSC_SOURCE_CONTRAST) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetContrast( val, t ), true );
        }
        /// e.g. '/vimix/current/saturation f 0.0'
        else if ( attribute.compare(OSC_SOURCE_SATURATION) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetSaturation( val, t ), true );
        }
        /// e.g. '/vimix/current/hue f 1.0'
        else if ( attribute.compare(OSC_SOURCE_HUE) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetHue( val, t ), true );
        }
        /// e.g. '/vimix/current/threshold f 1.0'
        else if ( attribute.compare(OSC_SOURCE_THRESHOLD) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetThreshold( val, t ), true );
        }
        /// e.g. '/vimix/current/gamma f 1.0'
        else if ( attribute.compare(OSC_SOURCE_GAMMA) == 0) {
            float val = 0.f, t = 0.f;
            arguments >> val;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetGammaValue( powf(10.f, val), t ), true );
        }
        /// e.g. '/vimix/current/color fff 1.0 0.5 0.9'
        else if ( attribute.compare(OSC_SOURCE_COLOR) == 0) {
            glm::vec3 g = glm::vec3(1.f);
            float t = 0.f;
            arguments >> g.x >> g.y >> g.z;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetGammaColor( g, t ), true );
        }
        /// e.g. '/vimix/current/invert f 1'
        else if ( attribute.compare(OSC_SOURCE_INVERT) == 0) {
            float v = 0.f;
            arguments >> v >> osc::EndMessage;
            target->call( new SetInvert( v ), true );
        }
        /// e.g. '/vimix/current/posterize f 1'
        else if ( attribute.compare(OSC_SOURCE_POSTERIZE) == 0) {
            float v = 0.f;
            float t = 0.f;
            arguments >> v;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new SetPosterize( v, t ), true );
        }
        /// e.g. '/vimix/current/correction f 1'
        else if (attribute.compare(OSC_SOURCE_CORRECTION) == 0) {
            float on = 1.f;
            if (!arguments.Eos()) {
                arguments >> on >> osc::EndMessage;
            }
            target->setImageProcessingEnabled(on > 0.5f);
        }
        /// e.g. '/vimix/current/flag f -1'
        else if ( attribute.compare(OSC_SOURCE_FLAG) == 0) {
            float f = -1.f;
            if (!arguments.Eos()) {
                arguments >> f >> osc::EndMessage;
            }
            target->call( new Flag( f ));
        }
        /// e.g. '/vimix/current/seek f 0.25' ; seek to 25% of duration
        /// e.g. '/vimix/current/seek iiii 0 0 25 500' ; seek to time
        else if ( attribute.compare(OSC_SOURCE_SEEK) == 0) {
            float t = 0.f;
            bool read_time = false;
            osc::ReceivedMessageArgumentStream args = arguments;
            try {
                arguments >> t >> osc::EndMessage;
                target->call( new Seek(t), true);
            } catch (osc::WrongArgumentTypeException &) {
                read_time = true;
            }
            if (read_time) {
                osc::int32 hh, mm, ss, ms;
                args >> hh >> mm >> ss >> ms >> osc::EndMessage;
                target->call( new Seek( hh, mm, ss, ms ), true );
            }
        }
        /// e.g. '/vimix/current/ffwd f 50'
        else if ( attribute.compare(OSC_SOURCE_FFWD) == 0) {
            float v = 0.f;
            float t = 0.f;
            arguments >> v;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call( new PlayFastForward( v, t ) );
        }
        /// e.g. '/vimix/current/speed f 0.25'
        else if (attribute.compare(OSC_SOURCE_SPEED) == 0) {
            float v = 0.f;
            float t = 0.f;
            arguments >> v;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            target->call(new PlaySpeed( v, t ), true);
        }
        /// e.g. '/vimix/current/contents s text'
        else if (attribute.compare(OSC_SOURCE_CONTENTS) == 0) {
            // get text
            const char *label = nullptr;
            arguments >> label >> osc::EndMessage;
            TextSource *textsrc = dynamic_cast<TextSource *>(target);
            if (textsrc && label) {
                textsrc->contents()->setText(label);
            }
        }
        /// e.g. '/vimix/current/uniform sf var 0.5'
        else if (attribute.compare(OSC_SOURCE_UNIFORM) == 0) {
            float t = 0.f;
            // get uniform name and value
            float uniform_value = NAN;
            const char *str = nullptr;
            arguments >> str >> uniform_value;
            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else
                arguments >> t >> osc::EndMessage;
            if (str && uniform_value != NAN) {
                target->call(new SetUniform(std::string(str), uniform_value, t), true);
            }
        }
        /// e.g. '/vimix/current/code s 'void mainImage(out vec4 o, in vec2 i) { o = vec4( i / iResolution.xy,1,1); }'
        else if (attribute.compare(OSC_SOURCE_CODE) == 0) {
            std::string code;
            const char *str = nullptr;
            arguments >> str >> osc::EndMessage;
            if (str && strlen(str) > 0) {
                target->call(new SetCode(std::string(str)), true);
                // show and refresh source editor if source is currently selected
                if (target == Mixer::manager().currentSource())
                    UserInterface::manager().showSourceEditor(target);
            }
        }
        /// e.g. '/vimix/current/filter sf blur 0.5'
        else if (attribute.compare(OSC_SOURCE_FILTER) == 0) {
            std::string filter_name;
            std::string filter_method;
            float filter_value = NAN;
            float t = 0.f;
            try {
                const char *str = nullptr;
                arguments >> str;
                filter_name = std::string(str);
            }
            // ignore invalid or Nil types
            catch (osc::WrongArgumentTypeException &) {
            }

            if (arguments.Eos())
                arguments >> osc::EndMessage;
            else {
                try {
                    const char *str = nullptr;
                    arguments >> str;
                    filter_method = std::string(str);
                }
                // ignore invalid or Nil types
                catch (osc::WrongArgumentTypeException &) {
                }
                if (arguments.Eos())
                    arguments >> osc::EndMessage;
                else {
                    arguments >> filter_value;
                    if (arguments.Eos())
                        arguments >> osc::EndMessage;
                    else {
                        arguments >> t >> osc::EndMessage;
                    }
                }
            }
            // operate on source
            target->call( new SetFilter(filter_name, filter_method, filter_value, t), true);
        }
        /// e.g. '/vimix/current/blending s screen'
        ///      '/vimix/current/blending i 1'
        else if (attribute.compare(OSC_SOURCE_BLENDING) == 0) {
            int mode = Shader::BLEND_NONE;
            std::string blend_mode;
            osc::ReceivedMessageArgumentStream args = arguments;
            try {
                float v = 0;
                arguments >> v >> osc::EndMessage;
                mode = round(v);
                if (mode >= 0 && mode < Shader::BLEND_NONE)
                    blend_mode = std::get<2>(Shader::blendingFunction[mode]);
                else
                    mode = Shader::BLEND_NONE;
            }
            // ignore invalid or Nil types
            catch (osc::WrongArgumentTypeException &) {
                mode = Shader::BLEND_NONE;
            }
            if (mode == Shader::BLEND_NONE) {
                const char *str = nullptr;
                args >> str >> osc::EndMessage;
                blend_mode = std::string(str);
            }
            // operate on source
            target->call( new SetBlending(blend_mode), true);
        }
        /// e.g. '/vimix/name/sync' or '/vimix/name/info'
        else if ( attribute.compare(OSC_SYNC) == 0 || attribute.compare(OSC_GET) == 0) {
            // this will require to send feedback status about source
            send_feedback = true;
        }
        // inform of invalid attribute name
        else {
            Log::Info(CONTROL_OSC_MSG "Unknown attribute '%s' for target %s.", attribute.c_str(), target->name().c_str());
        }

        // overwrite value if source locked
        if (target->locked())
            send_feedback = true;

    }
    catch (osc::MissingArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Missing argument for attribute '%s' for target %s.", attribute.c_str(), target->name().c_str());
    }
    catch (osc::ExcessArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Too many arguments for attribute '%s' for target %s.", attribute.c_str(), target->name().c_str());
    }
    catch (osc::WrongArgumentTypeException &e) {
        Log::Info(CONTROL_OSC_MSG "Invalid argument for attribute '%s' for target %s.", attribute.c_str(), target->name().c_str());
    }

    return send_feedback;
}

bool Control::receiveKineticAttribute(Automaton *target, AutomatonRig *rig, const std::string &attribute,
                                     osc::ReceivedMessageArgumentStream arguments)
{
    if (target == nullptr || rig == nullptr)
        return false;

    // the action to execute on the kinetic (see InputCallbacks::kineticCall)
    SourceCallback *action = nullptr;

    /// e.g. '/vimix/FreePath1/play' or '/vimix/FreePath1/play f 1' or '/vimix/FreePath1/play f 0'
    if ( attribute.compare(OSC_SOURCE_PLAY) == 0) {
        float on = 1.f;
        if ( !arguments.Eos())
            arguments >> on >> osc::EndMessage;
        action = new Play(on > 0.5f);
    }
    /// e.g. '/vimix/FreePath1/pause' or '/vimix/FreePath1/pause f 1' or '/vimix/FreePath1/pause f 0'
    else if ( attribute.compare(OSC_SOURCE_PAUSE) == 0) {
        float on = 1.f;
        if ( !arguments.Eos())
            arguments >> on >> osc::EndMessage;
        action = new Play(on < 0.5f);
    }
    /// e.g. '/vimix/FreePath1/replay'
    else if ( attribute.compare(OSC_SOURCE_REPLAY) == 0) {
        action = new RePlay;
    }
    /// e.g. '/vimix/FreePath1/enable' or '/vimix/FreePath1/enable f 1' or '/vimix/FreePath1/enable f 0'
    else if ( attribute.compare(OSC_OUTPUT_ENABLE) == 0) {
        float on = 1.f;
        if ( !arguments.Eos())
            arguments >> on >> osc::EndMessage;
        action = new Disable(on < 0.5f);
    }
    /// e.g. '/vimix/FreePath1/disable' or '/vimix/FreePath1/disable f 1' or '/vimix/FreePath1/disable f 0'
    else if ( attribute.compare(OSC_OUTPUT_DISABLE) == 0) {
        float on = 1.f;
        if ( !arguments.Eos())
            arguments >> on >> osc::EndMessage;
        action = new Disable(on > 0.5f);
    }

    if (action == nullptr)
        return false;

    // same behavior as input mapping (e.g. play of a single cycle plays it again)
    InputCallbacks::kineticCall(rig, target, action,
                                Metronome::manager().beats());
    delete action;

    return true;
}

bool Control::receiveBatchAttribute(int i, const std::string &attribute,
                       osc::ReceivedMessageArgumentStream arguments)
{
    bool send_feedback = false;

    if ( i < (int) Mixer::manager().liveSession()->numBatch() ) {
        // Batch sources target: apply attribute to all sources in the Batch
        // loop over batch list of sources
        SourceList _selection = Mixer::manager().liveSession()->getBatch(i);
        for (SourceList::iterator it = _selection.begin(); it != _selection.end(); ++it) {
            // apply attributes
            send_feedback |= Control::manager().receiveSourceAttribute( *it, attribute, arguments) ;
        }
    }
    else
        Log::Info(CONTROL_OSC_MSG "No batch %d", i);

    return send_feedback;
}

bool Control::receiveSessionAttribute(const std::string &attribute,
                       osc::ReceivedMessageArgumentStream arguments)
{
    bool send_feedback = false;

    try {
        if ( attribute.compare(OSC_SYNC) == 0) {
            send_feedback = true;
        }
        else if ( attribute.compare(OSC_SESSION_VERSION) == 0) {
            float v = 0.f;
            arguments >> v >> osc::EndMessage;
            size_t id = (int) ceil(v);
            std::list<uint64_t> snapshots = Action::manager().snapshots();
            if ( id <  snapshots.size() ) {
                for (size_t i = 0; i < id; ++i)
                    snapshots.pop_back();
                uint64_t snap = snapshots.back();
                Action::manager().restore(snap);
            }
            send_feedback = true;
        }
        else if ( attribute.compare(OSC_SESSION_OPEN) == 0) {
            const char *filename;
            arguments >> filename;
            if (arguments.Eos()) {
                arguments >> osc::EndMessage;
                Mixer::manager().open(filename);
            }
            else {
                float t = 0.f;
                arguments >> t >> osc::EndMessage;
                Settings::application.transition.duration = t;
                Mixer::manager().open(filename, true);
                TransitionView *tv = dynamic_cast<TransitionView*>( Mixer::manager().view(View::TRANSITION) );
                tv->play(true);
            }
        }
        else if ( attribute.compare(OSC_SESSION_SAVE) == 0) {
            Mixer::manager().save();
        }
        else if ( attribute.compare(OSC_SESSION_CLOSE) == 0) {
            if (arguments.Eos()) {
                arguments >> osc::EndMessage;
                Mixer::manager().close();
            }
            else {
                float t = 0.f;
                arguments >> t >> osc::EndMessage;
                Settings::application.transition.duration = t;
                Mixer::manager().close(true);
                TransitionView *tv = dynamic_cast<TransitionView*>( Mixer::manager().view(View::TRANSITION) );
                tv->play(true);
            }
        }
        // inform of invalid attribute name
        else {
            Log::Info(CONTROL_OSC_MSG "Unknown attribute '%s' for target 'session'", attribute.c_str());
        }

    }
    catch (osc::MissingArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Missing argument for attribute '%s' for target 'session'", attribute.c_str());
    }
    catch (osc::ExcessArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Too many arguments for attribute '%s' for target 'session'", attribute.c_str());
    }
    catch (osc::WrongArgumentTypeException &e) {
        Log::Info(CONTROL_OSC_MSG "Invalid argument for attribute '%s' for target 'session'", attribute.c_str());
    }

    return send_feedback;
}

void Control::receiveTriggerAttribute(const std::string &target, const std::string &attribute,
                                     osc::ReceivedMessageArgumentStream arguments)
{
    try {
        // target should be in the form /!i, with i the index of the trigger
        int t = -1;
        if ( !BaseToolkit::is_a_number(target.substr(strlen(OSC_TRIGGER)), &t) || t < 0 || t > INPUT_OSCTRIGGER_LAST - INPUT_OSCTRIGGER_FIRST ) {
            Log::Info(CONTROL_OSC_MSG "Invalid trigger '%s' (index from 0 to %d).", target.c_str(), INPUT_OSCTRIGGER_LAST - INPUT_OSCTRIGGER_FIRST);
            return;
        }

        // value of the trigger
        float value = 0.f;
        // e.g. /vimix/!9/value f 0.3
        if ( attribute.compare(OSC_TRIGGER_VALUE) == 0 )
            arguments >> value >> osc::EndMessage;
        // e.g. /vimix/!9/on : same as value 1
        else if ( attribute.compare(OSC_TRIGGER_ON) == 0 )
            value = 1.f;
        // e.g. /vimix/!9/off : same as value 0
        else if ( attribute.compare(OSC_TRIGGER_OFF) == 0 )
            value = 0.f;
        else {
            Log::Info(CONTROL_OSC_MSG "Unknown attribute '%s' for trigger %s.", attribute.c_str(), target.c_str());
            return;
        }

        // the trigger is active as long as its value is not 0
        input_access_.lock();
        input_values[INPUT_OSCTRIGGER_FIRST + t] = value;
        input_active[INPUT_OSCTRIGGER_FIRST + t] = value != 0.f;
        input_access_.unlock();
    }
    catch (osc::MissingArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Missing argument for attribute '%s' for trigger %s.", attribute.c_str(), target.c_str());
    }
    catch (osc::ExcessArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Too many arguments for attribute '%s' for trigger %s.", attribute.c_str(), target.c_str());
    }
    catch (osc::WrongArgumentTypeException &e) {
        Log::Info(CONTROL_OSC_MSG "Invalid argument for attribute '%s' for trigger %s.", attribute.c_str(), target.c_str());
    }
}


void Control::receiveStreamAttribute(const std::string &attribute,
                                     osc::ReceivedMessageArgumentStream arguments,
                                     const std::string &sender)
{
    try {
        if (Streaming::manager().enabled()) {
            // Stream request /vimix/stream/request
            if ( attribute.compare(OSC_STREAM_REQUEST) == 0 ) {
                osc::int32 port = 0;
                const char *label = nullptr;
                // read arguments, port is mandatory, label optionnal
                arguments >> port;
                if (arguments.Eos())
                    arguments >> osc::EndMessage;
                else
                    arguments >> label >> osc::EndMessage;
                // remove prevous identical stream
                Streaming::manager().removeStream(sender, (int) port);
                // add the requested stream to manager
                std::string clientname = label == nullptr ? sender.substr(0, sender.find_last_of(":")) : label;
                clientname += " [" + std::to_string(port) + "]";
                Streaming::manager().addStream(sender, (int) port, clientname);
            }
            // Stream disconnection request /vimix/stream/disconnect
            else if ( attribute.compare(OSC_STREAM_DISCONNECT) == 0 ) {

                NetworkToolkit::StreamConfig removed;

                // Port is given: remove stream from that sender at given port
                try {
                    osc::ReceivedMessageArgumentStream arg = arguments;
                    osc::int32 port = 0;
                    arg >> port;
                    // no exception, remove that port
                    removed = Streaming::manager().removeStream(sender, (int) port);
                    // silently ignore any other argument
                }
                catch (osc::WrongArgumentTypeException &) {
                }
                // no stream was removed by port
                if (!removed.port) {
                    // try by client name if given: remove all streams with that name
                    const char *label = nullptr;
                    arguments >> label >> osc::EndMessage;
                    // no exception, remove that label
                    Streaming::manager().removeStreams(label);
                }
            }
        }
    }
    catch (osc::MissingArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Missing argument for attribute '%s' for target %s.", attribute.c_str(), OSC_STREAM);
    }
    catch (osc::ExcessArgumentException &e) {
        Log::Info(CONTROL_OSC_MSG "Too many arguments for attribute '%s' for target %s.", attribute.c_str(), OSC_STREAM);
    }
    catch (osc::WrongArgumentTypeException &e) {
        Log::Info(CONTROL_OSC_MSG "Invalid argument for attribute '%s' for target %s.", attribute.c_str(), OSC_STREAM);
    }

}

// Numeric identifier of the class of a source, sent with '/vimix/xxx/type'.
// These codes are part of the public OSC API: do not renumber.
// Tens digit gives the family: 1 media, 2 stream, 3 session, 4 render/clone, 5 shader, 6 canvas.
// Most derived classes must be tested before their parent class.
static int sourceType(Source *s)
{
    if (dynamic_cast<SplitMediaSource *>(s))
        return 11;
    if (dynamic_cast<MultiFileSource *>(s))
        return 25;
    if (dynamic_cast<AudioSource *>(s))
        return 13;
    if (MediaSource *ms = dynamic_cast<MediaSource *>(s))
        return ms->mediaplayer()->isImage() ? 12 : 10;
    if (dynamic_cast<DeviceSource *>(s))
        return 21;
    if (dynamic_cast<ScreenCaptureSource *>(s))
        return 22;
    if (dynamic_cast<NetworkSource *>(s))
        return 23;
    if (dynamic_cast<SrtReceiverSource *>(s))
        return 24;
    if (dynamic_cast<PatternSource *>(s))
        return 26;
    if (dynamic_cast<TextSource *>(s))
        return 27;
    if (dynamic_cast<GenericStreamSource *>(s))
        return 20;
    if (dynamic_cast<SessionFileSource *>(s))
        return 30;
    if (dynamic_cast<SessionGroupSource *>(s))
        return 31;
    if (dynamic_cast<RenderSource *>(s))
        return 40;
    if (dynamic_cast<DraftSource *>(s))
        return 42;
    if (dynamic_cast<CloneSource *>(s))
        return 41;
    if (dynamic_cast<ShaderSource *>(s))
        return 50;
    if (dynamic_cast<CanvasSource *>(s))
        return 60;
    return 0;
}

void Control::sendSourceAttibutes(const IpEndpointName &remoteEndpoint,
                                    osc::ReceivedMessageArgumentStream arguments,
                                    std::string target, Source *s)
{
    // get source or current source
    Source *_s = s;
    if ( target.compare(OSC_CURRENT) == 0 )
        _s = Mixer::manager().currentSource();

    // ignore if no source
    if (!_s)
        return;

    // MediaSource cast, needed for playback-only attributes (seek, speed)
    MediaSource *_ms = dynamic_cast<MediaSource *>(_s);

    // read arguments list of string
    std::vector<std::string> attributes;
    while ( !arguments.Eos()) {
        try {
            // try to get a string
            const char *label = nullptr;
            arguments >> label ;
            // if no exception, add to list of attributes to send
            attributes.push_back(label);
        }
        catch (osc::WrongArgumentTypeException &) {
        }
    }

    // if no attribute is given, send default list of attributes
    if (attributes.size() == 0) {
        attributes.push_back("name");
        attributes.push_back("lock");
        attributes.push_back("play");
        attributes.push_back("depth");
        attributes.push_back("alpha");
    }

    // build socket to send message to indicated endpoint
    UdpTransmitSocket socket( IpEndpointName( remoteEndpoint.address, Settings::application.control.osc_port_send ) );

    // build messages packet
    char buffer[IP_MTU_SIZE];
    osc::OutboundPacketStream p( buffer, IP_MTU_SIZE );

    p.Clear();
    p << osc::BeginBundle();

    for (const std::string &attr : attributes) {

        // message always starts with '/vimix/' + target
        std::string address = std::string(OSC_PREFIX) + target;

        if (attr.compare("name") == 0) {
            address += OSC_SOURCE_NAME;
            // nested name to address the source (e.g. 'Bundle~Source'), or its name if not in live session
            std::string path = _s->name();
            Session *owner = nullptr;
            liveSourcePath(Mixer::manager().liveSession(), _s, path, &owner);
            p << osc::BeginMessage( address.c_str() ) << path.c_str() << osc::EndMessage;
        }
        else if (attr.compare("index") == 0) {
            address += "/index";
            // index in the session containing the source (live session or inside bundle)
            std::string path;
            Session *owner = nullptr;
            if ( liveSourcePath(Mixer::manager().liveSession(), _s, path, &owner) ) {
                int sourceIndex = owner->index( owner->find(_s) );
                p << osc::BeginMessage( address.c_str() ) << sourceIndex << osc::EndMessage;
            }
        }
        else if (attr.compare("failed") == 0) {
            address += "/failed";
            p << osc::BeginMessage( address.c_str() ) << (_s->failed() ? 1.f : 0.f) << osc::EndMessage;
        }
        else if (attr.compare("lock") == 0) {
            address += OSC_SOURCE_LOCK;
            p << osc::BeginMessage( address.c_str() ) << (_s->locked() ? 1.f : 0.f) << osc::EndMessage;
        }
        else if (attr.compare("play") == 0) {
            address += OSC_SOURCE_PLAY;
            p << osc::BeginMessage( address.c_str() ) << (_s->playing() ? 1.f : 0.f) << osc::EndMessage;
        }
        else if (attr.compare("pause") == 0) {
            address += OSC_SOURCE_PAUSE;
            p << osc::BeginMessage( address.c_str() ) << (_s->playing() ? 0.f : 1.f) << osc::EndMessage;
        }
        else if (attr.compare("alpha") == 0) {
            address += OSC_SOURCE_ALPHA;
            p << osc::BeginMessage( address.c_str() ) << _s->alpha(true) << osc::EndMessage;
        }
        else if (attr.compare("transparency") == 0) {
            address += OSC_SOURCE_TRANSPARENCY;
            p << osc::BeginMessage( address.c_str() ) << 1.f - _s->alpha(false) << osc::EndMessage;
        }
        else if (attr.compare("depth") == 0) {
            address += OSC_SOURCE_DEPTH;
            p << osc::BeginMessage( address.c_str() ) << _s->depth() << osc::EndMessage;
        }
        else if (attr.compare("position") == 0) {
            address += OSC_SOURCE_POSITION;
            p << osc::BeginMessage( address.c_str() )
              << _s->group(View::GEOMETRY)->translation_.x
              << _s->group(View::GEOMETRY)->translation_.y
              << osc::EndMessage;
        }
        else if (attr.compare("size") == 0) {
            address += OSC_SOURCE_SIZE;
            p << osc::BeginMessage( address.c_str() )
              << _s->group(View::GEOMETRY)->scale_.x
              << _s->group(View::GEOMETRY)->scale_.y
              << osc::EndMessage;
        }
        else if (attr.compare("angle") == 0) {
            address += OSC_SOURCE_ANGLE;
            p << osc::BeginMessage( address.c_str() ) << _s->group(View::GEOMETRY)->rotation_.z << osc::EndMessage;
        }
        else if (attr.compare("seek") == 0) {
            address += OSC_SOURCE_SEEK;
            float v = 0.f;
            if (_ms) {
                GstClockTime dur = _ms->mediaplayer()->timeline()->duration();
                GstClockTime pos = _ms->mediaplayer()->position();
                if (GST_CLOCK_TIME_IS_VALID(dur) && dur > 0)
                    v = (float)((double)pos / (double)dur);
            }
            p << osc::BeginMessage( address.c_str() ) << v << osc::EndMessage;
        }
        else if (attr.compare("uri") == 0) {
            address += "/uri";
            if (_ms) {
                std::string v = _ms->mediaplayer()->uri();
                p << osc::BeginMessage( address.c_str() ) << v.c_str() << osc::EndMessage;
            }
        }
        else if (attr.compare("speed") == 0) {
            address += OSC_SOURCE_SPEED;
            float v = _ms ? (float)_ms->mediaplayer()->playSpeed() : 1.f;
            p << osc::BeginMessage( address.c_str() ) << v << osc::EndMessage;
        }
        else if (attr.compare("correction") == 0) {
            address += OSC_SOURCE_CORRECTION;
            p << osc::BeginMessage( address.c_str() ) << (_s->imageProcessingEnabled() ? 1.f : 0.f) << osc::EndMessage;
        }
        else if (attr.compare("brightness") == 0) {
            address += OSC_SOURCE_BRIGHTNESS;
            p << osc::BeginMessage( address.c_str() ) << _s->processingShader()->brightness << osc::EndMessage;
        }
        else if (attr.compare("contrast") == 0) {
            address += OSC_SOURCE_CONTRAST;
            p << osc::BeginMessage( address.c_str() ) << _s->processingShader()->contrast << osc::EndMessage;
        }
        else if (attr.compare("saturation") == 0) {
            address += OSC_SOURCE_SATURATION;
            p << osc::BeginMessage( address.c_str() ) << _s->processingShader()->saturation << osc::EndMessage;
        }
        else if (attr.compare("hue") == 0) {
            address += OSC_SOURCE_HUE;
            p << osc::BeginMessage( address.c_str() ) << _s->processingShader()->hueshift << osc::EndMessage;
        }
        else if (attr.compare("threshold") == 0) {
            address += OSC_SOURCE_THRESHOLD;
            p << osc::BeginMessage( address.c_str() ) << _s->processingShader()->threshold << osc::EndMessage;
        }
        else if (attr.compare("gamma") == 0) {
            address += OSC_SOURCE_GAMMA;
            // encode as log10 to match the setter convention: val = log10(gamma.w)
            p << osc::BeginMessage( address.c_str() ) << log10f(_s->processingShader()->gamma.w) << osc::EndMessage;
        }
        else if (attr.compare("color") == 0) {
            address += OSC_SOURCE_COLOR;
            p << osc::BeginMessage( address.c_str() )
              << _s->processingShader()->gamma.x
              << _s->processingShader()->gamma.y
              << _s->processingShader()->gamma.z
              << osc::EndMessage;
        }
        else if (attr.compare("posterize") == 0) {
            address += OSC_SOURCE_POSTERIZE;
            p << osc::BeginMessage( address.c_str() ) << (float)_s->processingShader()->nbColors << osc::EndMessage;
        }
        else if (attr.compare("invert") == 0) {
            address += OSC_SOURCE_INVERT;
            p << osc::BeginMessage( address.c_str() ) << (float)_s->processingShader()->invert << osc::EndMessage;
        }
        else if (attr.compare("corner") == 0) {
            address += OSC_SOURCE_CORNER;
            // inverse of the setter: corners[i] = data_[j].component -/+ 1
            const Group *g = _s->group(View::GEOMETRY);
            p << osc::BeginMessage( address.c_str() )
              << g->data_[0].x - 1.f << g->data_[0].y - 1.f
              << g->data_[1].x - 1.f << g->data_[1].y + 1.f
              << g->data_[2].x + 1.f << g->data_[2].y - 1.f
              << g->data_[3].x + 1.f << g->data_[3].y + 1.f
              << osc::EndMessage;
        }
        else if (attr.compare("blending") == 0) {
            address += OSC_SOURCE_BLENDING;
            p << osc::BeginMessage( address.c_str() ) << (osc::int32)_s->blendingShader()->blending << osc::EndMessage;
        }
        else if (attr.compare("type") == 0) {
            address += OSC_SOURCE_TYPE;
            p << osc::BeginMessage( address.c_str() ) << (osc::int32) sourceType(_s) << osc::EndMessage;
        }
        else if (attr.compare("id") == 0) {
            address += OSC_SOURCE_ID;
            // unique ids are below 10^18 (BaseToolkit::uniqueId), safe as signed int64
            p << osc::BeginMessage( address.c_str() ) << (osc::int64) _s->id() << osc::EndMessage;
        }
    }

    // send bundle
    p << osc::EndBundle;
    socket.Send( p.Data(), p.Size() );
}


void Control::sendSourcesStatus(const IpEndpointName &remoteEndpoint, osc::ReceivedMessageArgumentStream arguments)
{
    // always start to send status of current source
    sendSourceAttibutes(remoteEndpoint, arguments, OSC_CURRENT);

    //  (if an argument is given, it indicates the number of sources to update)
    Session *se = Mixer::manager().liveSession();
    const int num_source = (int) se->size();
    float N = num_source;
    if ( !arguments.Eos())
        arguments >> N >> osc::EndMessage;
    N = MIN(N, (float) num_source);

    // build socket to send message to indicated endpoint
    UdpTransmitSocket socket( IpEndpointName( remoteEndpoint.address, Settings::application.control.osc_port_send ) );

    // Calculate required buffer size dynamically
    // Each source sends 3 messages:
    // 1. OSC address (~32 bytes) + float value (4 bytes) + OSC overhead (~20 bytes) = ~56 bytes
    // 2. OSC address (~32 bytes) + float value (4 bytes) + OSC overhead (~20 bytes) = ~56 bytes
    // 3. OSC address (~32 bytes) + string name (~64 bytes max) + OSC overhead (~20 bytes) = ~116 bytes
    // Total per source: ~228 bytes
    // Bundle overhead: ~32 bytes
    size_t bytes_per_source = 228;
    size_t bundle_overhead = 32;
    size_t buffer_size = bundle_overhead + (bytes_per_source * (size_t)N);

    // Allocate buffer dynamically
    char* buffer = new char[buffer_size];
    osc::OutboundPacketStream p( buffer, buffer_size );

    p.Clear();
    p << osc::BeginBundle();

    int i = 0;
    char oscaddr[128];
    // index of current source in live session (-1 if not in live session)
    SourceList::iterator it_current = se->find(Mixer::manager().currentSource());
    int index_current = it_current != se->end() ? se->index(it_current) : -1;
    // return status of all listed sources (up to N)
    for (; i < num_source && i < (int) N; ++i) {
        // send status of currently selected
        snprintf(oscaddr, 128, OSC_PREFIX OSC_CURRENT "/%d", i);
        p << osc::BeginMessage( oscaddr ) << (index_current == i ? 1.f : 0.f) << osc::EndMessage;

        // send status of alpha
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_ALPHA, i);
        p << osc::BeginMessage( oscaddr ) <<  liveSourceAtIndex(i)->alpha(true) << osc::EndMessage;

        // send name
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_NAME, i);
        p << osc::BeginMessage( oscaddr ) <<  liveSourceAtIndex(i)->name().c_str() << osc::EndMessage;

        // send id
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_ID, i);
        p << osc::BeginMessage( oscaddr ) <<  (osc::int64) liveSourceAtIndex(i)->id() << osc::EndMessage;
    }
    // zeros for non listed sources
    for (; i < (int) N ; ++i) {
        // reset status of currently selected
        snprintf(oscaddr, 128, OSC_PREFIX OSC_CURRENT "/%d", i);
        p << osc::BeginMessage( oscaddr ) <<  0.f << osc::EndMessage;

        // reset status of alpha
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_ALPHA, i);
        p << osc::BeginMessage( oscaddr ) <<  0.f << osc::EndMessage;

        // no name
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_NAME, i);
        p << osc::BeginMessage( oscaddr ) <<  "" << osc::EndMessage;

        // no id
        snprintf(oscaddr, 128, OSC_PREFIX "/%d" OSC_SOURCE_ID, i);
        p << osc::BeginMessage( oscaddr ) << (osc::int64) 0 << osc::EndMessage;
    }

    p << osc::EndBundle;
    socket.Send( p.Data(), p.Size() );

    // Clean up dynamic allocation
    delete[] buffer;
}

void Control::sendBatchStatus(const IpEndpointName &remoteEndpoint)
{
    // build socket to send message to indicated endpoint
    UdpTransmitSocket socket( IpEndpointName( remoteEndpoint.address, Settings::application.control.osc_port_send ) );

    // data structures to browse batch
    std::vector<SourceIdList> pl = Mixer::manager().liveSession()->getAllBatch();
    Session *_session = Mixer::manager().liveSession();

    // Calculate required buffer size dynamically
    // For each batch, we send 2 messages:
    // 1. /vimix/batch#i/index with N integers (4 bytes each) + OSC address (~32 bytes) + overhead (~20 bytes)
    // 2. /vimix/batch#i/alpha with N floats (4 bytes each) + OSC address (~32 bytes) + overhead (~20 bytes)
    // Calculate total number of sources across all batches
    size_t total_sources = 0;
    for (const auto& batch : pl) {
        total_sources += batch.size();
    }
    // Per batch: 2 messages * (32 address + 20 overhead) = ~104 bytes
    // Per source in batch: 2 values * 4 bytes = 8 bytes
    size_t bytes_per_batch = 104;
    size_t bytes_per_source = 8;
    size_t bundle_overhead = 32;
    size_t buffer_size = bundle_overhead + (bytes_per_batch * pl.size()) + (bytes_per_source * total_sources);

    // Allocate buffer dynamically
    char* buffer = new char[buffer_size];
    osc::OutboundPacketStream p( buffer, buffer_size );

    p.Clear();
    p << osc::BeginBundle();

    int i = 0;
    char oscaddr[128];

    // batch list
    for (auto plit = pl.begin(); plit != pl.end(); ++plit, ++i) {

        snprintf(oscaddr, 128, OSC_PREFIX "/batch#%d/index" , i);
        p << osc::BeginMessage( oscaddr );

        for (auto id = plit->begin(); id != plit->end(); ++id) {
            p << _session->index( _session->find( *id ) );
        }

        p << osc::EndMessage;
    }

    // alpha of all sources in all batches
    i = 0;
    for (auto plit = pl.begin(); plit != pl.end(); ++plit, ++i) {

        snprintf(oscaddr, 128, OSC_PREFIX "/batch#%d" OSC_SOURCE_ALPHA, i);
        p << osc::BeginMessage( oscaddr );

        for (auto id = plit->begin(); id != plit->end(); ++id) {
            SourceList::iterator s = _session->find( *id );
            if (s != _session->end() )
                p << (*s)->alpha(true);
        }

        p << osc::EndMessage;
    }

    p << osc::EndBundle;
    socket.Send( p.Data(), p.Size() );

    // Clean up dynamic allocation
    delete[] buffer;
}

void Control::sendOutputStatus(const IpEndpointName &remoteEndpoint)
{
    // build socket to send message to indicated endpoint
    UdpTransmitSocket socket( IpEndpointName( remoteEndpoint.address, Settings::application.control.osc_port_send ) );

    // build messages packet
    char buffer[IP_MTU_SIZE];
    osc::OutboundPacketStream p( buffer, IP_MTU_SIZE );

    p.Clear();
    p << osc::BeginBundle();

    /// output attributes
    p << osc::BeginMessage( OSC_PREFIX OSC_OUTPUT OSC_OUTPUT_ENABLE );
    p << (Settings::application.render.disabled ? 0.f : 1.f);
    p << osc::EndMessage;
    p << osc::BeginMessage( OSC_PREFIX OSC_OUTPUT OSC_OUTPUT_FADING );
    p << Mixer::manager().liveSession()->fading();
    p << osc::EndMessage;

    p << osc::EndBundle;
    socket.Send( p.Data(), p.Size() );
}


void Control::keyboardCalback(GLFWwindow* w, int key, int, int action, int mods)
{
    if (UserInterface::manager().keyboardAvailable())
    {
        // keys without modifiers in any windows
        if (!mods) {
            int _key = layoutKey(key);
            Control::manager().input_access_.lock();
            if (_key >= GLFW_KEY_A && _key <= GLFW_KEY_A + INPUT_KEYBOARD_LAST - INPUT_KEYBOARD_FIRST) {
                Control::manager().input_active[INPUT_KEYBOARD_FIRST + _key - GLFW_KEY_A] = action > GLFW_RELEASE;
                Control::manager().input_values[INPUT_KEYBOARD_FIRST + _key - GLFW_KEY_A] = action > GLFW_RELEASE ? 1.f : 0.f;
            }
            else if (_key >= GLFW_KEY_KP_0 && _key <= GLFW_KEY_KP_0 + INPUT_NUMPAD_LAST - INPUT_NUMPAD_FIRST) {
                Control::manager().input_active[INPUT_NUMPAD_FIRST + _key - GLFW_KEY_KP_0] = action > GLFW_RELEASE;
                Control::manager().input_values[INPUT_NUMPAD_FIRST + _key - GLFW_KEY_KP_0] = action > GLFW_RELEASE ? 1.f : 0.f;
            }
            Control::manager().input_access_.unlock();

        }

        // keys with actions in any window
        if (action == GLFW_PRESS && !mods) {
            if (key == GLFW_KEY_SPACE)
                UserInterface::manager().togglePlay();
            else if (key == GLFW_KEY_RIGHT)
                UserInterface::manager().sessionNavigate(UserInterface::NAV_NEXT);
            else if (key == GLFW_KEY_LEFT)
                UserInterface::manager().sessionNavigate(UserInterface::NAV_PREVIOUS);
            else if (key == GLFW_KEY_UP)
                UserInterface::manager().sessionNavigate(UserInterface::NAV_UP);
            else if (key == GLFW_KEY_DOWN)
                UserInterface::manager().sessionNavigate(UserInterface::NAV_DOWN);
        }

        // keys in non-main window
        if ( w != Rendering::manager().mainWindow().window() )
        {
#if defined(APPLE)
            if ( key == GLFW_KEY_Q && action == GLFW_PRESS && mods == GLFW_MOD_SUPER  )
#else
            if ( key == GLFW_KEY_Q && action == GLFW_PRESS && mods == GLFW_MOD_CONTROL  )
#endif
            {
                // Quit on CTRL+Q (if no main window)
                if (glfwGetWindowAttrib(Rendering::manager().mainWindow().window(), GLFW_VISIBLE)
                    == GL_FALSE) {
                    // close rendering manager = quit
                    Rendering::manager().close();
                }
            }
            else if  ( key == GLFW_KEY_F12 && action == GLFW_PRESS && !mods) {
                // toggle output disabled (as F12 in main window, handled by UserInterface there)
                Settings::application.render.disabled = !Settings::application.render.disabled;
            }
            else if  ( key == GLFW_KEY_ESCAPE && action == GLFW_RELEASE) {
                // close current window on ESC
                Rendering::manager().deactivateOutput(w);
            }
        }
    }
}

bool Control::inputActive (uint id)
{
    input_access_.lock();
    const bool ret = input_active[MIN(id,INPUT_MAX)];
    input_access_.unlock();

    return ret && !Settings::application.mapping.disabled;
}

float Control::inputValue (uint id)
{
    input_access_.lock();
    const float ret = input_values[MIN(id,INPUT_MAX)];
    input_access_.unlock();

    return ret;
}

bool Control::inputAnalog (uint id)
{
    return ( id >= INPUT_GAMEPAD_1_FIRST_AXIS && id <= INPUT_GAMEPAD_1_LAST_AXIS ) ||
           ( id >= INPUT_GAMEPAD_2_FIRST_AXIS && id <= INPUT_GAMEPAD_2_LAST_AXIS ) ||
           ( id >= INPUT_OSCTRIGGER_FIRST && id <= INPUT_OSCTRIGGER_LAST );
}

std::string Control::inputLabel(uint id)
{
    std::string label;

    if ( id >= INPUT_KEYBOARD_FIRST && id <= INPUT_KEYBOARD_LAST )
    {
        label = std::string( 1, 'A' + (char) (id -INPUT_KEYBOARD_FIRST) );
    }
    else if ( id >= INPUT_NUMPAD_FIRST && id <= INPUT_NUMPAD_LAST )
    {
        static std::vector< std::string > pad_labels = { "0", "1", "2", "3", "4", "5",
                                                  "6", "7", "8", "9", ".", "/", "*", "-", "+"
                                                };
        label = pad_labels[id -INPUT_NUMPAD_FIRST];
    }
    else if ( (id >= INPUT_GAMEPAD_1_FIRST && id <= INPUT_GAMEPAD_1_LAST) ||
              (id >= INPUT_GAMEPAD_2_FIRST && id <= INPUT_GAMEPAD_2_LAST) )
    {
        static std::vector< std::string > joystick_labels = { "Button A", "Button B", "Button X", "Button Y",
                                                       "Left bumper", "Right bumper", "Back", "Start",
                                                       "Guide", "Left thumb", "Right thumb",
                                                       "Up", "Right", "Down", "Left",
                                                       "Left Axis X", "Left Axis Y", "Left Trigger",
                                                       "Right Axis X", "Right Axis Y", "Right Trigger" };
        if (id <= INPUT_GAMEPAD_1_LAST)
            label = joystick_labels[id - INPUT_GAMEPAD_1_FIRST];
        else
            label = joystick_labels[id - INPUT_GAMEPAD_2_FIRST];
    }
    else if ( id >= INPUT_OSCTRIGGER_FIRST && id <= INPUT_OSCTRIGGER_LAST )
    {
        // same as the OSC target of the trigger, e.g. /vimix/!3
        label = std::string( "/vimix" OSC_TRIGGER ) + std::to_string(id - INPUT_OSCTRIGGER_FIRST);
    }
    else if ( id >= INPUT_TIMER_FIRST && id <= INPUT_TIMER_LAST )
    {
        label = std::string( "Beat ") + std::to_string(id - INPUT_TIMER_FIRST + 1);
    }

    return label;
}

//
// hack to convert GLFW key-press correction depending on keyboard layout
//
int Control::layoutKey(int key)
{
#if (GLFW_VERSION_MAJOR * 1000 + GLFW_VERSION_MINOR * 100 >= 3300) // 3.3+
    static int  _keyMap[GLFW_KEY_LAST];
    static bool _initialized = false;
    if (!_initialized) {

        // default 1 to 1 correspondance for all GLFW keys
        for(int i=0; i < GLFW_KEY_LAST; ++i)
            _keyMap[i] = i;

        // conversion of alphabetical keys from keyboard layout
        for(int l=GLFW_KEY_SEMICOLON; l < GLFW_KEY_LEFT_BRACKET; ++l) {
            int sc = glfwGetKeyScancode(l);
            if ( sc > 0 ) {
                const char* key_name = glfwGetKeyName(l, sc);
                if (key_name) {
                    int letter = (int)key_name[0];

                    // Convert to upper-case
                    if (letter >= 97 && letter <= 122)
                        letter -= 32;

                    _keyMap[l] = letter;
                }
            }
        }

        _initialized = true;
    }

//    fprintf(stderr, "%d pressed; converted to %d\n", key, _keyMap[key]);
    return _keyMap[key];
#else
    return key;
#endif
}
