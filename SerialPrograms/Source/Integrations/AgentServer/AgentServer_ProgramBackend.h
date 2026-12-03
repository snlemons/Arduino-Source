/*  Agent Server: Program Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The production AgentBackend. Programs are listed from the app's program
 *  lists (the same ones the program selector shows, see AllPanelLists.h), and
 *  opened and read through the program tracker (Integrations/ProgramTracker.h),
 *  which opens them in the main window's program list.
 */

#ifndef PokemonAutomation_AgentServer_ProgramBackend_H
#define PokemonAutomation_AgentServer_ProgramBackend_H

#include <atomic>
#include "ControllerInput/ControllerInput.h"
#include "Integrations/ProgramTracker.h"
#include "AgentServer_Backend.h"

namespace PokemonAutomation{
namespace AgentServer{


class ProgramBackend
    : public AgentBackend
    , private ProgramTracker::StateListener
{
public:
    //  Reads the program lists, which depend on the developer mode setting, so
    //  construct it after the settings are loaded. read_output_file() reads
    //  from "output_folder" (ending with '/'): by default, program_output_folder().
    explicit ProgramBackend(std::string output_folder = program_output_folder());
    virtual ~ProgramBackend();

    virtual std::vector<AgentProgramInfo> list_programs() const override;
    virtual void open_program(const std::string& identifier) override;
    virtual std::optional<AgentProgramStatus> program_status() const override;
    virtual void start_program(uint64_t program_id, const PreStartCheck& check) override;
    virtual void stop_program(uint64_t program_id) override;
    virtual StateChangeSignal& program_state_changes() override;
    virtual AgentProgramOptions get_options() const override;
    virtual AgentProgramOptions set_options(const std::string& identifier, const JsonObject& changes) override;
    virtual std::shared_ptr<const ImageRGB32> console_frame(uint64_t program_id) override;
    virtual AgentControllerStatus controller_status(uint64_t program_id) override;
    virtual bool press(uint64_t program_id, const InputStep& step, const ControllerGuard& guard) override;
    virtual bool release_controller(uint64_t program_id, const ControllerGuard& guard) override;
    virtual std::string read_text(const ImageViewRGB32& image, Language language, TextLayout layout) override;
    virtual std::vector<std::string> recent_log_lines(size_t count) override;
    virtual AgentInputControl& input_control() override;
    virtual std::optional<std::string> read_output_file(const std::string& file_name) const override;

    //  What tells it that the user uses the controls (keyboard or gamepad
    //  input in the app), for the takeover rule (AgentInputControl). Its
    //  owner registers it with global_input_add_observer() (it isn't
    //  registered here, so tests don't start the app's keyboard tracker).
    ControllerInputListener& user_input_observer(){
        return m_user_input_observer;
    }

    //  The folder programs write their output files to (ending with '/'):
    //  they name them relative to the working directory, as Box Sorter does
    //  its catalogue. On Windows and Linux that is USER_FILE_PATH(); on macOS
    //  it is the folder that holds the app.
    static std::string program_output_folder();

private:
    //  ProgramTracker::StateListener
    virtual void on_program_state_changed() override;

private:
    //  Built once: the lists only change when the app restarts.
    const std::vector<AgentProgramInfo> m_programs;
    StateChangeSignal m_state_changes;
    AgentInputControl m_input_control{m_state_changes};

    //  On the input tracker's thread: tells m_input_control.
    struct UserInputObserver : public ControllerInputListener{
        explicit UserInputObserver(AgentInputControl& control)
            : m_control(control)
        {}
        virtual void run_controller_input(ControllerInputState& state) override;
        AgentInputControl& m_control;
        //  Part E: track the holding transition (start/end) for the DEBUG log.
        //  Atomic: run_controller_input() runs on the input tracker's thread,
        //  and tests call it on the test thread.
        std::atomic<bool> m_was_holding{false};
    };
    UserInputObserver m_user_input_observer{m_input_control};
    const std::string m_output_folder;
};



}
}
#endif
