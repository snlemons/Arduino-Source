/*  Agent Server: Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The narrow interface every agent tool is written against, and the single
 *  test seam of the Agent API:
 *  - Production: AgentServer_ProgramBackend.h, which goes through the app's
 *    program lists and the program tracker (Integrations/ProgramTracker.h).
 *  - Tests: AgentServer_FakeBackend.h, with fake programs.
 *
 *  Tools (AgentServer_Tools.cpp) turn a tool call into calls on this interface
 *  and its answers into the tool's JSON result. The backend knows nothing about
 *  MCP or JSON-RPC.
 *
 *  Growing it: each new capability (open a program, status, start/stop/wait,
 *  options, screenshot/OCR/inputs, locations, program output, ...) is a new
 *  pure virtual method with its own small value types, added next to the ones
 *  below. Existing methods don't change shape.
 *
 *  Contract for implementations:
 *  - Methods are called on HTTP handler threads (thread-pool threads), possibly
 *    several at once, so they must be thread-safe.
 *  - They may block, but must not wait indefinitely on the GUI thread: the
 *    service is stopped from the GUI thread on exit, and stopping waits for the
 *    tool calls in flight. Use a timeout or a cancellable wait.
 *  - Report failures the agent should see and react to (unknown program, a
 *    program is running, ...) by throwing AgentToolError with a message written
 *    for the agent. Any other exception is reported as a tool error too.
 */

#ifndef PokemonAutomation_AgentServer_Backend_H
#define PokemonAutomation_AgentServer_Backend_H

#include <functional>
#include <memory>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "Common/Cpp/Time.h"
#include "Common/Cpp/Json/JsonValue.h"
#include "CommonFramework/Globals.h"
#include "CommonFramework/Language.h"
#include "Integrations/ProgramTrackerInterfaces.h"
#include "AgentServer_InputControl.h"
#include "AgentServer_InputSteps.h"
#include "AgentServer_StateChangeSignal.h"

namespace PokemonAutomation{

class JsonObject;
class ImageRGB32;
class ImageViewRGB32;

namespace AgentServer{


//  A failure the agent should read and react to.
class AgentToolError : public std::runtime_error{
public:
    using std::runtime_error::runtime_error;
};

//  The error when the program a tool checked is no longer the open one.
inline const std::string& PROGRAM_CHANGED_ERROR = OPEN_PROGRAM_CHANGED_ERROR;

//  How tools name a program in their messages.
inline std::string program_name(const std::string& identifier){
    return "program '" + identifier + "'";
}

//  The error when a tool's wait ends because the service is stopping.
inline const std::string SHUTTING_DOWN_ERROR =
    "the agent API is shutting down (SerialPrograms is closing, or the user turned the API off); "
    "when you can connect again, call program_status";


//  One program in the app's program lists.
struct AgentProgramInfo{
    std::string identifier;     //  e.g. "PokemonLZA:ShinyHunt-BenchSit". Unique; how tools name a program.
    std::string display_name;   //  e.g. "Bench Sit"
    std::string category;       //  the program's category, e.g. "Pokémon LZA"
    std::string section;        //  the heading it is listed under, e.g. "Shiny Hunting"; may be empty
};


//  The open program, as its panel shows it.
struct AgentProgramStatus{
    std::string identifier;
    ProgramState state;
    std::string stats;          //  the stats text the panel shows; may be empty
    WallClock last_state_change;
    std::optional<ProgramStop> last_stop;   //  how its latest run ended; nothing while it runs

    //  Which opening of a program this is: it changes when another program
    //  is opened, or this one is opened again.
    uint64_t program_id;
};


//  The open program's options.
struct AgentProgramOptions{
    std::string identifier;
    JsonValue options;          //  an object keyed by option name, as the program's settings save it
};

//  The AgentToolError for set_options() rejecting options, one line per
//  rejected option.
inline AgentToolError rejected_options_error(const std::vector<std::string>& errors){
    if (errors.size() == 1){
        return AgentToolError("set_options changed nothing: " + errors[0]);
    }
    std::string message = "set_options changed nothing (" + std::to_string(errors.size()) + " problems):";
    for (const std::string& error : errors){
        message += "\n- " + error;
    }
    return AgentToolError(message);
}
//  The controller of the open program's console.
struct AgentControllerStatus{
    bool ready = false;
    std::string name;           //  e.g. "Nintendo Switch: Pro Controller"; may be empty
    std::string error;          //  why it can't take inputs, or ""
};

//  How the text read_text reads is laid out.
enum class TextLayout{
    BLOCK,      //  a paragraph
    LINE,       //  one line
    WORD,       //  one word
};


//  The largest program output file read_output_file() reads: a catalogue of
//  all 32 boxes Box Sorter can sort is under 1 MB.
const size_t MAX_OUTPUT_FILE_BYTES = 2 * 1024 * 1024;


class AgentBackend{
public:
    virtual ~AgentBackend() = default;

    //  Every program the user can open from the program lists, in list order.
    virtual std::vector<AgentProgramInfo> list_programs() const = 0;

    //  Opens the program's panel as if the user had picked it from the
    //  program list, with its saved settings. Opening the program that is
    //  already open keeps it as it is. "identifier" is one of list_programs().
    //  Throws AgentToolError, and leaves the open panel as it is, while the
    //  open program is running or stopping (program_busy_error()) or if the
    //  panel can't be opened.
    virtual void open_program(const std::string& identifier) = 0;

    //  The open program, or nothing if no program is open.
    virtual std::optional<AgentProgramStatus> program_status() const = 0;

    //  Start or stop the open program "program_id" (from its status) as its
    //  Start/Stop button does. Throw AgentToolError with the reason if it
    //  didn't start (e.g. its options are invalid, or it isn't stopped) or
    //  stop (it isn't running), and PROGRAM_CHANGED_ERROR if it isn't the
    //  open program any more. stop_program() returns once the program's run
    //  has ended. start_program() makes "check", if not empty, as the
    //  program starts (see PreStartCheck), and throws AgentToolError with
    //  its answer if that refuses.
    virtual void start_program(uint64_t program_id, const PreStartCheck& check) = 0;
    virtual void stop_program(uint64_t program_id) = 0;

    //  Notified whenever a program's state changes. That may be another
    //  program than the open one (e.g. while one panel replaces another).
    virtual StateChangeSignal& program_state_changes() = 0;

    //  The open program's options, in the form its settings save them
    //  (TrackableProgram::current_options()): not its console setup. Throws
    //  AgentToolError (NO_OPEN_PROGRAM_ERROR) if no program is open.
    virtual AgentProgramOptions get_options() const = 0;

    //  Changes the options named in "changes" of the open program, which
    //  must be "identifier" when the change is made (otherwise it throws
    //  PROGRAM_CHANGED_ERROR and nothing changes), (some of
    //  get_options()'s keys), all or nothing, as apply_option_changes() does
    //  (Common/Cpp/Options/ConfigOptionChanges.h) with the program's own
    //  validity check. Returns the program and its options right after the
    //  change. Throws AgentToolError, and nothing changes, if any option is
    //  rejected (rejected_options_error(), one line per option), or if
    //  nothing was tried: no program is open (NO_OPEN_PROGRAM_ERROR), it is
    //  running or stopping (program_busy_error()), SerialPrograms is in a
    //  nested event loop (NESTED_EVENT_LOOP_ERROR), or the change couldn't
    //  be made in time.
    virtual AgentProgramOptions set_options(const std::string& identifier, const JsonObject& changes) = 0;

    //  ---- The open program's console: video, OCR, controller and log ----
    //
    //  "program_id" is the open program's, from its status. These throw
    //  PROGRAM_CHANGED_ERROR if it isn't the open program any more, and
    //  AgentToolError if it has no console or more than one (the agent API
    //  supports single-console programs only). They don't check whether the
    //  program is running: the tools do (see AgentServer_InputControl.h).

    //  The console's latest video frame. Throws AgentToolError if there is
    //  no video (e.g. no capture card selected).
    virtual std::shared_ptr<const ImageRGB32> console_frame(uint64_t program_id) = 0;

    //  The console's controller: whether it is ready, its name, and why it
    //  can't take inputs ("" if it can).
    virtual AgentControllerStatus controller_status(uint64_t program_id) = 0;

    //  Queue one press of "step" on the console's controller, through
    //  "guard" (the arbitration, see AgentInputControl): its buttons, d-pad and sticks held together for
    //  step.hold_ms, then released. Returns at once (it doesn't wait for the
    //  press to end), and whether it was queued (false: the guard refused).
    //  Throws AgentToolError if the controller doesn't take it.
    virtual bool press(uint64_t program_id, const InputStep& step, const ControllerGuard& guard) = 0;

    //  Cancel the commands queued on the console's controller and release
    //  every button and stick, through "guard". Returns at once, and
    //  whether it was done. Throws AgentToolError if the controller is
    //  missing or doesn't take it.
    virtual bool release_controller(uint64_t program_id, const ControllerGuard& guard) = 0;

    //  PA's OCR (the OCR library set in Global Settings) on "image". Throws
    //  AgentToolError if the OCR data for "language" isn't installed.
    virtual std::string read_text(const ImageViewRGB32& image, Language language, TextLayout layout) = 0;

    //  The last "count" lines of the app's log, oldest first.
    virtual std::vector<std::string> recent_log_lines(size_t count) = 0;

    //  The arbitration of the controller between the agent's direct inputs,
    //  programs and the user.
    virtual AgentInputControl& input_control() = 0;
    //  The contents of "file_name", a file programs write to SerialPrograms'
    //  output folder (e.g. Box Sorter's catalogue), or nothing if there is
    //  no such file. "file_name" is a plain file name the tools checked
    //  (box_catalogue_file_name()). Throws AgentToolError if it isn't a file
    //  that can be read, or is larger than MAX_OUTPUT_FILE_BYTES.
    virtual std::optional<std::string> read_output_file(const std::string& file_name) const = 0;
};


//  The open program's status. Throws NO_OPEN_PROGRAM_ERROR if none is open.
inline AgentProgramStatus open_program_status(const AgentBackend& backend){
    std::optional<AgentProgramStatus> status = backend.program_status();
    if (!status){
        throw AgentToolError(NO_OPEN_PROGRAM_ERROR);
    }
    return std::move(*status);
}



}
}
#endif
