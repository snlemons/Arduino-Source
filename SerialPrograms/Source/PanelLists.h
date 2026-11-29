/*  Program Tabs
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#ifndef PokemonAutomation_ProgramTabs_H
#define PokemonAutomation_ProgramTabs_H

#include <QWidget>
#include "CommonFramework/Panels/PanelList.h"

class QComboBox;

namespace PokemonAutomation{


// The program selection UI on the left side of the program window.
// It has a dropdown menu to select which Switch game's program list to show, and
// a display list window to show the current active game's program list.
// This class owns the a vector of PanelListDescriptor. A PanelListDescriptor is
// like a generator for the programs and their UIs for a game.
class ProgramSelect : public QWidget{
public:
    ProgramSelect(QWidget& parent, PanelHolder& holder);

    void lock();
    void unlock();

    // Load the panel specified in the persistent setting.
    void load_persistent_panel();

    // Open a program as if the user had picked it: show its list, select it
    // and load its panel. Returns "" on success, otherwise an error.
    std::string open_program(const std::string& identifier);

    virtual QSize sizeHint() const override;

private:
    void add(std::unique_ptr<PanelListDescriptor> list);
    void change_list(int index);

private:
    PanelHolder& m_holder;

    std::vector<std::unique_ptr<PanelListDescriptor>> m_lists;
    std::map<std::string, int> m_tab_map;

    //  Program identifier -> index of the list it is in. Filled on the first
    //  open_program() call.
    std::map<std::string, size_t> m_list_index_by_identifier;

    QComboBox* m_dropdown;

    bool m_locked = false;

    int m_active_index = -1;
    PanelListWidget* m_active_list = nullptr;
};



}
#endif
