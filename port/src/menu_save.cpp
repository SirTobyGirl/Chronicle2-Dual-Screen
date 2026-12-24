#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <format>
#include <string>
#include <utility>

#include "dngmenu.hpp"
#include "mainloop.hpp"
#include "mapselect.hpp"
#include "menu_mouse.hpp"
#include "menuaqua.hpp"
#include "menucls1.hpp"
#include "menucommon.hpp"
#include "menumain.hpp"
#include "menuop.hpp"
#include "mg_drawprim.hpp"
#include "mg_math.hpp"
#include "mg_memory.hpp"
#include "mglib.hpp"
#include "platform/file_pick.hpp"
#include "platform/save_sync.hpp"
#include "ps2_save.hpp"
#include "save_slots.hpp"
#include "sound.hpp"

extern mgCMemory SaveMenuStack;

namespace {
constexpr const char *kReadFailedNotice = "Could not read the save folder. Return and try again.";

// The port's own steps of the file list, past the retail ones (SAVE_LIST_PHASE_*).
constexpr int kPhaseAskCloudFolder = 100; // choose a folder for the cloud saves?
constexpr int kPhaseCloudWait = 101;      // the picker is open, or the folder is being read
constexpr int kPhasePs2Wait = 102;        // the picker for a PlayStation 2 save is open

CSaveMenuClass *active_menu;
int             input_wait;
bool            cloud_picked;  // the wait began with the folder picker
bool            cloud_retried; // reading the chosen folder has been tried again from here
int             cloud_frames;

// The state asks Android, so it is read a few times a second and at once after a request.
save_sync::State CloudState(bool now = false) {
    static save_sync::State                      state = save_sync::State::Unavailable;
    static std::chrono::steady_clock::time_point read;
    const auto                                   time = std::chrono::steady_clock::now();
    if (now || time - read > std::chrono::milliseconds(250)) {
        state = save_sync::GetState();
        read = time;
    }
    return state;
}

// The folder's name as the menu's font can show it.
std::string CloudFolder(std::size_t length) {
    std::string name = save_sync::Folder();
    for (char &c : name) {
        if (c < ' ' || c > '~') {
            c = '?';
        }
    }
    return name.size() > length ? name.substr(0, length - 2) + ".." : name;
}

void Text(CDC2Mes *message, const char *text) {
    // CDC2Mes's string path rebuilds and resets the fade every StepMsg. Build
    // once through ClsMes, then let its -2 direct-message state keep animating.
    message->MakeMsg(-1);
    message->ClsMes::MakeMesWin(const_cast<char *>(text), 1, 1);
    message->msg_change = false;
}

void ShowList(CSaveMenuClass &menu) {
    menu.page = SAVE_MENU_PAGE_FILE_LIST;
    menu.phase = SAVE_LIST_PHASE_SELECT;
    menu.ExeScript(const_cast<char *>("MES2_CNL"));
    MenuMesForm[2]->draw_flag = false;
    menu.list_form->draw_flag = true;
    const int rows = SaveSlotRows(SaveSlots, menu.mode == SAVE_MENU_MODE_SAVE);
    menu.cursor_form->draw_flag = rows > 0;
    menu.scrlbar_form->draw_flag = rows > 3;
    SetMenuReturnMsgCtrl(true);
    input_wait = 4;
}

CDC2Mes *NoticeWindow(CSaveMenuClass &menu) {
    menu.phase = SAVE_LIST_PHASE_NOTICE;
    auto *message = MenuDCMsg[2];
    message->MsgPreset(MENU_SCRIPT_MES_DEFAULT, LanguageCode);
    message->SetAbsPos(5);
    message->push_button = 1;
    MenuMesForm[2]->draw_flag = true;
    menu.cursor_form->draw_flag = false;
    input_wait = 4;
    return message;
}

void Notice(CSaveMenuClass &menu, const char *text) {
    Text(NoticeWindow(menu), text);
}

void Notice(CSaveMenuClass &menu, int message) {
    NoticeWindow(menu)->MakeMsg(message);
}

void Ask(CSaveMenuClass &menu, const std::string &text, int phase) {
    menu.ExeScript(const_cast<char *>("FILE_OKBTN"));
    auto *message = MenuDCMsg[2];
    message->MsgPreset(MENU_SCRIPT_MES_YESNO, LanguageCode);
    message->SetAbsPos(5);
    Text(message, text.c_str());
    message->SetMsgCursor(1);
    MenuMesForm[2]->draw_flag = true;
    menu.phase = phase;
    input_wait = 4;
}

void CloudWait(CSaveMenuClass &menu, bool pick) {
    pick ? save_sync::Pick() : save_sync::Now();
    cloud_picked = pick;
    cloud_frames = 0;
    Notice(menu, pick ? "Choose a folder for your cloud saves." : "Reading the cloud folder...");
    menu.phase = kPhaseCloudWait;
}

int CloudSaves() {
    return static_cast<int>(std::ranges::count_if(SaveSlots.saves, [](const SaveSlot &slot) { return slot.cloud && !slot.cloud_action; }));
}

// The folder has been read, or not: shows what came of it.
void CloudDone(CSaveMenuClass &menu, CMemoryCardManager &manager) {
    const bool saving = menu.mode == SAVE_MENU_MODE_SAVE;
    const auto state = CloudState(true);
    SaveSlotRefresh(manager, !saving);
    ShowList(menu);
    menu.select = 0;
    menu.top = 0;
    menu.list_jump = true;
    if (state == save_sync::State::Failed) {
        if (cloud_retried && !cloud_picked) {
            Ask(menu, "The cloud folder cannot be read.\nChoose a folder again?", kPhaseAskCloudFolder);
        } else {
            Notice(menu, "The cloud folder could not be read.\nPlease try again.");
        }
        cloud_retried = true;
        return;
    }
    if (state != save_sync::State::Ready) {
        return; // the picker was left without a choice
    }
    cloud_retried = false;
    if (const int count = CloudSaves(); count > 0) {
        Notice(menu, std::format("{} cloud save{} in this folder.", count, count == 1 ? "" : "s").c_str());
    } else {
        Notice(menu, saving ? "No saves in this folder yet.\nChoose Cloud save again to save there." : "No saves in this folder yet.");
    }
}

// The "Cloud save" row was chosen.
void CloudAction(CSaveMenuClass &menu) {
    MenuSePlay(SYSTEM_SE_DECIDE);
    switch (CloudState(true)) {
        case save_sync::State::Unavailable:
            return;
        case save_sync::State::Off:
            Ask(menu, "Cloud saves are kept in a folder you\nchoose, on this device or in the cloud,\nsuch as Google Drive. Choose one now?", kPhaseAskCloudFolder);
            return;
        case save_sync::State::Ready:
            if (menu.mode == SAVE_MENU_MODE_SAVE && SaveSlots.cloud_first_free >= 0) {
                menu.save_kind = SAVE_FILE_NEW;
                Ask(menu, "Save to the cloud folder\nas a new cloud save?", SAVE_LIST_PHASE_CONFIRM_SAVE);
                return;
            }
            [[fallthrough]];
        case save_sync::State::Failed:
        case save_sync::State::Picking:
        case save_sync::State::Syncing:
            CloudWait(menu, false);
            return;
    }
}

// The "PlayStation 2 save" row was chosen.
void Ps2Action(CSaveMenuClass &menu) {
    MenuSePlay(SYSTEM_SE_DECIDE);
    file_pick::Pick(kPs2FileMaxBytes);
    cloud_frames = 0;
    Notice(menu, "Choose a save file (.psu, .max)\nor a memory card (.ps2).");
    menu.phase = kPhasePs2Wait;
}

std::string Ps2Result(const Ps2Import &result) {
    if (result.found == 0) {
        return "There is no save of this game\nin that file.";
    }
    if (result.not_saved > 0) {
        return "The save could not be written.\nIs there room on this device?";
    }
    if (result.imported > 0) {
        return result.imported == 1 ? std::format("Done. It is now File {}.", result.number + 1) : std::format("Done. {} saves were added.", result.imported);
    }
    return result.already > 0 ? "This save is already in your list." : "This save is damaged\nand cannot be used.";
}

void Ps2Done(CSaveMenuClass &menu, CMemoryCardManager &manager, file_pick::State state) {
    if (state == file_pick::State::Idle) { // left without a choice
        ShowList(menu);
        return;
    }
    const auto      bytes = file_pick::Take(); // also after a failure, which is over with it
    const Ps2Import result = state == file_pick::State::Chosen ? SaveSlotImportPs2(bytes) : Ps2Import{};
    SaveSlotRefresh(manager, true);
    ShowList(menu);
    if (result.imported > 0) {
        const auto row = std::ranges::find_if(SaveSlots.saves, [&](const SaveSlot &slot) { return !slot.Action() && !slot.cloud && !slot.autosave && !slot.second_card && slot.number == result.number; });
        menu.select = row != SaveSlots.saves.end() ? static_cast<int>(row - SaveSlots.saves.begin()) : 0;
        menu.top = std::max(0, menu.select - 2);
        menu.list_jump = true;
    }
    Notice(menu, state == file_pick::State::Chosen ? Ps2Result(result).c_str() : "This file could not be read.");
}

const char *CloudRowText(bool saving) {
    static std::string text;
    switch (CloudState()) {
        case save_sync::State::Picking:
        case save_sync::State::Off:
        case save_sync::State::Unavailable:
            text = "No folder chosen. Select to choose one.";
            break;
        case save_sync::State::Syncing:
            text = "Syncing...";
            break;
        case save_sync::State::Failed:
            text = "Folder not read yet. Select to try again.";
            break;
        case save_sync::State::Ready: {
            // Its name asks Android as well: kept until the next change of state.
            static std::chrono::steady_clock::time_point read;
            static std::string                           folder;
            const auto                                   now = std::chrono::steady_clock::now();
            if (folder.empty() || now - read > std::chrono::seconds(1)) {
                folder = CloudFolder(20);
                read = now;
            }
            text = std::format("{}: {}", folder, saving ? "new cloud save" : "look for new saves");
            break;
        }
    }
    return text.c_str();
}

void Close(CSaveMenuClass &menu) {
    menu.FadeOutMenu(40, 0);
    menu.CBaseMenuClass::mode = MENU_ASK_MODE_CLOSE;
    SaveSlotNew = false;
}

void Load(CSaveMenuClass &menu, CMemoryCardManager &manager) {
    manager.file_no = menu.select;
    manager.SetFuncNo(MC_FUNC_LOAD);
    menu.phase = SAVE_LIST_PHASE_LOADING;
    MenuMesForm[2]->draw_flag = false;
    menu.cursor_form->draw_flag = false;
}

void Position(CSaveMenuClass &menu) {
    const int rows = SaveSlotRows(SaveSlots, menu.mode == SAVE_MENU_MODE_SAVE);
    menu.select = std::clamp(menu.select, 0, std::max(0, rows - 1));
    menu.top = std::clamp(menu.top, std::max(0, menu.select - 2), menu.select);
    menu.top = std::min(menu.top, std::max(0, rows - 3));
    static char actions[3][6] = {"list0", "list1", "list2"};
    if (menu.cursor_form) {
        menu.cursor_form->SetAction(actions[menu.select - menu.top]);
    }
    if (menu.list_form) {
        CalcMenu1(164.0f - 80.0f * menu.top, &menu.list_form->y, 4, 4, menu.list_jump);
    }
    MenuPosData->FormStep();
    // Neither opening, cancelling, nor completing an operation exposes a card.
    for (int i = 0; i < 2; ++i) {
        if (menu.slot_form[i]) {
            menu.slot_form[i]->draw_flag = false;
        }
        if (MenuMesForm[4 + i]) {
            MenuMesForm[4 + i]->draw_flag = false;
        }
    }
    if (MenuMesForm[7]) {
        MenuMesForm[7]->draw_flag = false;
    }
    if (menu.title_form) {
        int x = 0;
        int y = 0;
        MenuDCMsg[3]->StepMsg();
        menu.title_form->GetPutPosXY(const_cast<char *>("msgpos"), x, y);
        MenuDCMsg[3]->SetMovePosCenteringGyou(0, x, y);
        menu.title_form->GetPutPosXY(const_cast<char *>("msgpos_sub0"), x, y);
        MenuDCMsg[6]->StepMsg();
        MenuDCMsg[6]->SetMovePosCenteringGyou(0, x, y);
    }
    int range[2] = {6, 250};
    if (menu.scrlbar_parts[0] && menu.scrlbar_parts[1] && menu.scrlbar_parts[2]) {
        LocalFunc_AdjustScrlBar(menu.scrlbar_parts, menu.scrlbar_pos, range, menu.top,
                                static_cast<float>(std::max(3, rows)), 3, menu.list_jump);
    }
    menu.list_jump = false;
}
} // namespace

void CSaveMenuClass::SetDlInfoMsg(int /*unused*/, int /*unused*/) {
    if (MenuMesForm[7]) {
        MenuMesForm[7]->draw_flag = false;
    }
}

void CSaveMenuClass::EnvSetSave(int kind) {
    auto *manager = SaveSlotManager();
    SaveSlotNew = kind == SAVE_FILE_NEW;
    manager->file_no = select;
    manager->SetFuncNo(MC_FUNC_SAVE);
    phase = SAVE_LIST_PHASE_SAVING;
    MenuMesForm[2]->draw_flag = false;
    cursor_form->draw_flag = false;
    SetMenuReturnMsgCtrl(false);
}

int CSaveMenuClass::KeyStep() {
    active_menu = this;
    auto      *manager = SaveSlotManager();
    auto      *message = MenuDCMsg[2];
    const bool saving = mode == SAVE_MENU_MODE_SAVE;
    if (first_step) {
        first_step = false;
        slot = 0;
        step = SAVE_MENU_STEP_READY;
        SaveSlotRefresh(*manager, !saving);
        cloud_retried = false;
        select = manager->GetUpdateFile();
        if (select < 0) {
            // Nothing saved yet: a plain new save, below the cloud row, stays the one that is offered.
            select = !SaveSlots.saves.empty() && SaveSlots.saves[0].cloud_action && saving ? static_cast<int>(SaveSlots.saves.size()) : 0;
        }
        top = std::max(0, select - 2);
        list_jump = true;
        chapter8_start = saving ? CheckStartChapter8(GetSaveData()) : 0;
        ShowList(*this);
        MenuDCMsg[3]->MakeMsg(saving ? 0xC1D : 0xC1E);
        if (SaveSlots.read_failed) {
            Notice(*this, kReadFailedNotice);
        } else if (!saving && std::ranges::all_of(SaveSlots.saves, &SaveSlot::Action)) {
            Notice(*this, "No saves found.");
        }
    }
    if (CBaseMenuClass::mode == MENU_ASK_MODE_OPEN) {
        if (FadeCheckMenu()) {
            MenuCommonInfo->key_enable = true;
            CBaseMenuClass::mode = MENU_ASK_MODE_NONE;
            if (chapter8_start) {
                ExeScript(const_cast<char *>("CLR_SV_INITMSG"));
                step = SAVE_MENU_STEP_NOTICE;
            }
        }
    } else if (CBaseMenuClass::mode == MENU_ASK_MODE_CLOSE) {
        if (FadeCheckMenu()) {
            manager->FinishForMC();
            if (saving) {
                ResetMapInfo();
                ReStartEnvSoundMenu();
                MenuMainScene->StopBGM(0);
                MenuMainScene->LoadBGM(bgm_status.load_no, dc2::memory::RemainingBytes(SaveMenuStack));
                MenuMainScene->SetActiveBgmStatus(&bgm_status);
                MenuMainScene->StepSnd();
            }
            return 1;
        }
    } else if (step == SAVE_MENU_STEP_NOTICE) {
        if (MenuCommonInfo->CheckPushButton()) {
            ExeScript(const_cast<char *>("CLR_SV_ENDMSG"));
            step = SAVE_MENU_STEP_READY;
            input_wait = 4;
        }
    } else {
        if (MenuCommonInfo->key_enable) {
            MenuMouseSave(*this);
        }
        int pushed = ConvertCheckPushButton(MenuCommonInfo->CheckPushButton());
        int keys = MenuCommonInfo->CheckSelectKey();
        int lr = MenuCommonInfo->CheckLRKey();
        input_wait = std::max(0, input_wait - 1);
        switch (phase) {
            case SAVE_LIST_PHASE_SELECT: {
                int move = !!(keys & MENU_SELECT_KEY_DOWN) - !!(keys & MENU_SELECT_KEY_UP);
                if (lr & (MENU_SELECT_KEY_L1 | MENU_SELECT_KEY_L2)) {
                    move -= 2;
                } else if (lr & (MENU_SELECT_KEY_R1 | MENU_SELECT_KEY_R2)) {
                    move += 2;
                }
                int rows = SaveSlotRows(SaveSlots, saving);
                if (rows && MenuKeySelectCheck(move, &select, &top, 0, rows, 3, MENU_CURSOR_LIMIT_CLAMP)) {
                    MenuSePlay(SYSTEM_SE_CURSOR);
                    input_wait = 4;
                }
                if (input_wait) {
                    break;
                }
                if (pushed == MENU_PUSH_BUTTON_CANCEL) {
                    if (chapter8_start && save_count == 0) {
                        ExeScript(const_cast<char *>("CLR_SV_CONFIRM"));
                        phase = SAVE_LIST_PHASE_LOAD_NOTICE;
                    } else {
                        Close(*this);
                    }
                    MenuSePlay(SYSTEM_SE_CANCEL);
                    break;
                }
                if (pushed != MENU_PUSH_BUTTON_DECIDE || rows == 0) {
                    break;
                }
                if (SaveSlots.read_failed) {
                    Notice(*this, kReadFailedNotice);
                    break;
                }
                bool            is_new = SaveSlotIsNew(SaveSlots, select, saving);
                const SaveSlot *entry = is_new ? nullptr : &SaveSlots.saves[select];
                if (entry && entry->cloud_action) {
                    CloudAction(*this);
                    break;
                }
                if (entry && entry->ps2_action) {
                    Ps2Action(*this);
                    break;
                }
                if (!saving && entry->state != SaveSlotState::Ready) {
                    Notice(*this, SaveSlotStatus(entry->state));
                    break;
                }
                if (mode == SAVE_MENU_MODE_GYORACE_LOAD && entry->info.fish_num <= 0) {
                    Notice(*this, 0x13AA);
                    ExeScript(const_cast<char *>("NOT_FISH"));
                    message->SetMsgVolumeNoOne(entry->number + 1);
                    break;
                }
                // The autosave has no file number for the confirmation to name.
                if (!saving && entry->autosave) {
                    Load(*this, *manager);
                    MenuSePlay(SYSTEM_SE_DECIDE);
                    break;
                }
                // The two kinds of save count their files from 1 each, so a cloud save is named as one.
                if (entry && entry->cloud && mode != SAVE_MENU_MODE_GYORACE_LOAD && !chapter8_start) {
                    save_kind = SAVE_FILE_OVERWRITE;
                    Ask(*this, std::format("{} cloud save {}?", saving ? "Overwrite" : "Load", entry->number + 1),
                        saving ? SAVE_LIST_PHASE_CONFIRM_SAVE : SAVE_LIST_PHASE_CONFIRM_LOAD);
                    MenuSePlay(SYSTEM_SE_DECIDE);
                    break;
                }
                ExeScript(const_cast<char *>("FILE_OKBTN"));
                message->MsgPreset(MENU_SCRIPT_MES_YESNO, LanguageCode);
                message->SetAbsPos(5);
                if (saving) {
                    save_kind = is_new ? SAVE_FILE_NEW : SAVE_FILE_OVERWRITE;
                    if (is_new) {
                        // No occupied entry can reach this prompt.
                        message->SetMsgVolumeNoOne(manager->GetSaveDataSize(MC_SIZE_SAVE_TOTAL) / 1024 + 4);
                        message->MakeMsg(0xBC3);
                    } else {
                        message->SetMsgVolumeNoOne(entry->number + 1);
                        message->MakeMsg(chapter8_start ? 0xC44 : 0xBC4);
                    }
                    phase = SAVE_LIST_PHASE_CONFIRM_SAVE;
                } else {
                    message->SetMsgVolumeNoOne(entry->number + 1);
                    if (mode == SAVE_MENU_MODE_GYORACE_LOAD) {
                        int values[2] = {entry->number + 1, entry->info.fish_num};
                        message->SetMsgVolumeNo(values, 2);
                        message->MakeMsg(0x13A9);
                    } else {
                        message->MakeMsg(0xBE0);
                    }
                    phase = SAVE_LIST_PHASE_CONFIRM_LOAD;
                }
                message->SetMsgCursor(1);
                MenuMesForm[2]->draw_flag = true;
                MenuSePlay(SYSTEM_SE_DECIDE);
                input_wait = 4;
                break;
            }
            case kPhaseCloudWait: {
                // A request takes a moment to show, and the first frames would still find the state from before it.
                const auto state = CloudState();
                ++cloud_frames;
                if (cloud_frames > 30 && state != save_sync::State::Picking && state != save_sync::State::Syncing) {
                    CloudDone(*this, *manager);
                } else if (pushed == MENU_PUSH_BUTTON_CANCEL && !input_wait) {
                    ShowList(*this); // it goes on in the background
                    MenuSePlay(SYSTEM_SE_CANCEL);
                }
                break;
            }
            case kPhasePs2Wait: {
                const auto state = file_pick::GetState();
                if (++cloud_frames > 30 && state != file_pick::State::Picking) {
                    Ps2Done(*this, *manager, state);
                }
                break;
            }
            case kPhaseAskCloudFolder:
            case SAVE_LIST_PHASE_CONFIRM_SAVE:
            case SAVE_LIST_PHASE_CONFIRM_LOAD: {
                int before = message->GetMsgCursor();
                int answer = message->YesNoCursor();
                if (before != answer) {
                    input_wait = 6;
                }
                if (input_wait) {
                    break;
                }
                if (pushed == MENU_PUSH_BUTTON_CANCEL || (pushed == MENU_PUSH_BUTTON_DECIDE && answer != 0)) {
                    ShowList(*this);
                    MenuSePlay(SYSTEM_SE_CANCEL);
                } else if (pushed == MENU_PUSH_BUTTON_DECIDE) {
                    if (phase == kPhaseAskCloudFolder) {
                        CloudWait(*this, true);
                    } else if (phase == SAVE_LIST_PHASE_CONFIRM_SAVE) {
                        EnvSetSave(save_kind);
                    } else {
                        Load(*this, *manager);
                    }
                    MenuSePlay(SYSTEM_SE_DECIDE);
                }
                break;
            }
            case SAVE_LIST_PHASE_SAVING:
            case SAVE_LIST_PHASE_LOADING: {
                bool writing = phase == SAVE_LIST_PHASE_SAVING;
                if (!manager->Step()) {
                    break;
                }
                if (manager->error.code != MC_ERROR_NONE) {
                    Notice(*this, writing ? 0xBC1 : 0xBC6);
                    break;
                }
                message->MsgPreset(MENU_SCRIPT_MES_DEFAULT, LanguageCode);
                message->SetAbsPos(5);
                message->push_button = 1;
                message->MakeMsg(writing ? (chapter8_start ? 0xC45 : 0xBC0) : 0xBE2);
                MenuMesForm[2]->draw_flag = true;
                phase = writing ? SAVE_LIST_PHASE_SAVE_DONE : SAVE_LIST_PHASE_LOAD_DONE;
                if (writing) {
                    ++save_count;
                    ++TreeMapSaveNum;
                    select = manager->file_no;
                }
                input_wait = 4;
                MenuSePlay(SYSTEM_SE_COMPLETE);
                break;
            }
            case SAVE_LIST_PHASE_SAVE_DONE:
            case SAVE_LIST_PHASE_NOTICE:
                if (pushed && !input_wait) {
                    ShowList(*this);
                }
                break;
            case SAVE_LIST_PHASE_LOAD_DONE:
                if (pushed && !input_wait) {
                    MenuArg.end_code = MENU_END_LOAD;
                    MenuArg.result[0] = manager->load_program_loop_no;
                    MenuArg.result[1] = manager->load_map_no;
                    MenuArg.result[2] = manager->load_dungeon_no;
                    MenuArg.result[3] = manager->load_floor_id;
                    MenuArg.result[4] = manager->load_dng_tree_flag;
                    Close(*this);
                }
                break;
            case SAVE_LIST_PHASE_LOAD_NOTICE: {
                int answer = message->YesNoCursor2(0);
                if (answer == MES_YESNO_YES) {
                    Close(*this);
                } else if (answer == MES_YESNO_NO) {
                    ShowList(*this);
                }
                break;
            }
        }
    }
    Position(*this);
    return 0;
}

void SaveFileListDraw(int &tex_block, float *pos, int alpha) {
    if (!active_menu || alpha <= 0) {
        return;
    }
    auto &menu = *active_menu;
    auto *texture = mgTexManager.GetTexture(const_cast<char *>("save"), -1);
    if (!texture) {
        return;
    }
    const int count = SaveSlotRows(SaveSlots, menu.mode == SAVE_MENU_MODE_SAVE);
    // Draw only the visible window of the catalog, including one row during a
    // scroll. Neither memory nor submitted geometry grows with the save count.
    int         first = std::max(0, menu.top - 1);
    int         last = std::min(count, menu.top + 4);
    mgRect<int> panel;
    panel.Set(0, 0x42, LanguageCode > 0 ? 0x1CA : 0x17E, 0x4A);
    SetMenuScissor({0, 162, mgScreenWidth - 1, 402});
    MenuReloadTexture(tex_block, menu.tex_block[1]);
    auto *prim = GetMenuPrim();
    SetSpriteEnv(prim, MENU_SPRITE_ENV_TEXTURE);
    prim->Begin(MG_PRIM_SPRITE);
    prim->Texture(texture);
    for (int row = first; row < last; ++row) {
        float y = pos[1] + 80.0f * row;
        prim->Color(0, 0, 0, alpha / 3);
        PrimQuad(prim, pos[0] + 3, y + 3, panel);
        prim->Color(128, 128, 128, alpha);
        PrimQuad(prim, pos[0], y, panel);
    }
    prim->End();
    MenuReloadTexture(tex_block, MenuArg.mes_tex_block);
    CMenuFont                     font;
    static std::array<CDC2Mes, 5> row_messages;
    font.SetClearance(14, 20);
    font.SetColor(128, 128, 128, alpha);
    for (int row = first; row < last; ++row) {
        int x = static_cast<int>(pos[0]) + 18;
        int y = static_cast<int>(pos[1] + 80.0f * row);
        if (y + 18 < 100 || y + 18 > mgScreenHeight) {
            continue;
        }
        // Message drawing changes the shared clip. Restore it for each row,
        // including an unused-file row following a chapter message.
        SetMenuScissor({0, 162, mgScreenWidth - 1, 402});
        if (std::cmp_less(row, SaveSlots.saves.size()) && SaveSlots.saves[row].cloud_action) {
            font.DrawDirect(const_cast<char *>("Cloud save"), x, y + 12);
            font.DrawDirect(const_cast<char *>(CloudRowText(menu.mode == SAVE_MENU_MODE_SAVE)), x, y + 40);
            continue;
        }
        if (std::cmp_less(row, SaveSlots.saves.size()) && SaveSlots.saves[row].ps2_action) {
            font.DrawDirect(const_cast<char *>("PlayStation 2 save"), x, y + 12);
            font.DrawDirect(const_cast<char *>("Bring in a save from a PS2 or an emulator"), x, y + 40);
            continue;
        }
        auto      &row_message = row_messages[row - first];
        const auto messages = GetMenuMainMessageBuffer();
        row_message.SetMessData(messages, messages);
        row_message.MsgPreset(MENU_SCRIPT_MES_NO_WIN);
        const bool  is_new = SaveSlotIsNew(SaveSlots, row, menu.mode == SAVE_MENU_MODE_SAVE);
        const auto *slot = is_new ? nullptr : &SaveSlots.saves[row];
        row_message.SetMsgVolumeNoOne(is_new ? SaveSlotFirstFree(SaveSlots) + 1 : slot->number + 1);
        row_message.MakeMsg(0xC27);
        row_message.line_pos[0][0] = x;
        row_message.line_pos[0][1] = slot && slot->autosave ? -100 : y + 12;
        row_message.line_pos_on[0] = true;
        row_message.line_pos[1][0] = x;
        row_message.line_pos[1][1] = is_new ? y + 40 : -100;
        row_message.line_pos_on[1] = true;
        if (is_new || slot->state != SaveSlotState::Ready) {
            row_message.SetMsgAlpha(alpha);
            row_message.StepMsg();
            row_message.DrawMsg();
            SetMenuScissor({0, 162, mgScreenWidth - 1, 402});
            if (slot) {
                font.DrawDirect(const_cast<char *>(SaveSlotStatus(slot->state)), x, y + 38);
                if (slot->autosave) {
                    font.DrawDirect(const_cast<char *>("Autosave"), x, y + 12);
                }
                if (slot->cloud) {
                    font.DrawDirect(const_cast<char *>("Cloud"), x + 380, y + 12);
                }
            }
            continue;
        }
        const auto        &info = slot->info;
        unsigned long long minutes =
            std::min(static_cast<unsigned long long>(info.play_time / (50 * 60)), 999ULL * 60 + 59);
        // Retail draws the zero-padded clock separately from its localized row.
        char clock[32];
        std::snprintf(clock, sizeof(clock), "%3llu:%02llu", minutes / 60, minutes % 60);
        font.DrawDirect(clock, x, y + 40);
        int           map = info.map_no;
        constexpr int dungeon_maps[] = {55, 57, 58, 64, 79, 97, 160};
        if (info.program_loop_no == LOOP_DUNGEON && info.dungeon_no >= 0 && info.dungeon_no < 7) {
            map = dungeon_maps[info.dungeon_no];
        }
        if (map == 41) {
            map = 11;
        }
        char *title = map >= 0 && map < 256 ? GetMapTitle(map) : nullptr;
        char *titles[1] = {title};
        row_message.SetMsgItemNo(titles, 1);
        int chapter = info.progress == 100 ? 11 : info.progress >= 4 ? info.progress - 2
                                              : info.progress >= 2   ? 1
                                                                     : 0;
        int chapters[1] = {0xC7F + std::clamp(chapter, 0, 11)};
        row_message.SetMsgItemNo(chapters, 1);
        row_message.MakeMsg(0xC26);
        const int positions[4][2] = {
            {x,       slot->autosave ? -100 : y + 12},
            {x,       -100                          },
            {x + 135, y + 12                        },
            {x + 135, y + 40                        }
        };
        for (int line = 0; line < 4; ++line) {
            row_message.line_pos[line][0] = positions[line][0];
            row_message.line_pos[line][1] = positions[line][1];
            row_message.line_pos_on[line] = true;
        }
        row_message.SetMsgAlpha(alpha);
        row_message.StepMsg();
        row_message.DrawMsg();
        SetMenuScissor({0, 162, mgScreenWidth - 1, 402});
        if (slot->cloud) {
            font.DrawDirect(const_cast<char *>("Cloud"), x + 380, y + 12);
        }
        if (slot->second_card) {
            font.DrawDirect(const_cast<char *>("(import 2)"), x + 290, y + 40);
        }
        if (slot->autosave) {
            font.DrawDirect(const_cast<char *>("Autosave"), x, y + 12);
        }
    }
    ResetMenuScissor();
}
