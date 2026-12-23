/* pt_views.c - Commands, menus, theme, view definitions and view callbacks for Potato. */

#include "pt.h"

#include "libdesktop/draw/textures.h"
#include "libdesktop/platform/clipboard.h"
#include "libdesktop/platform/data.h"
#include "libdesktop/platform/image.h"
#include "libdesktop/platform/input.h"
#include "libdesktop/platform/system.h"
#include "libdesktop/sys/log.h"

#include <stdio.h>
#include <string.h>

enum
{
	PT_TIMER_EVAL = 1,
	PT_TIMER_RESOURCES = 2,
	/* How often the resource timer sweeps up what posts did not bring. */
	PT_RESOURCE_SWEEP_MS = 250,
	PT_TITLE_BAR_HEIGHT = 48,
	PT_TITLE_PAD = 10,
	PT_TITLE_GAP = 12,
	PT_LOGO_WIDTH = 24,
	PT_CAPTION_BUTTON = 40,
	PT_CAPTION_GAP = 4,
	PT_NAV_WIDTH = 32,
	PT_MENU_WIDTH = 36,
	PT_TOOLBAR_GAP = 8,
	PT_NAV_COST = PT_NAV_WIDTH + PT_TOOLBAR_GAP,
	PT_TOOLBAR_FIXED = PT_MENU_WIDTH + PT_TOOLBAR_GAP + 4 * PT_NAV_COST,
	PT_TOOLBAR_MAX_WIDTH = 760 + PT_TOOLBAR_FIXED,
	PT_ADDRESS_TARGET = 280,
	PT_FIND_PAD = 8,
	PT_FIND_GAP = 6,
	PT_FIND_BUTTON = 30,
	PT_FIND_COUNT_WIDTH = 64,
	PT_FIND_EDIT_TARGET = 160
};

/* First to leave the toolbar, first to appear in the menu. */
static const uint32_t navigation_overflow[] = {PT_ID_HOME, PT_ID_FORWARD, PT_ID_REFRESH};

/* ---- Command table ------------------------------------------------------------------------------------------ */

static const ui_command pt_commands[PT_COMMAND_COUNT] = {
	{.id = PT_CMD_OPEN_FILE,
     .text = DD_STR("&Open file..."),
     .name = DD_STR("open_file"),
     .icon = PT_ICON_OPEN,
     .keys = {UI_MOD_CTRL | 'O'}},
	{.id = PT_CMD_BACK,
     .text = DD_STR("&Back"),
     .name = DD_STR("history_back"),
     .icon = PT_ICON_BACK,
     .keys = {UI_MOD_ALT | UI_KEY_LEFT}},
	{.id = PT_CMD_FORWARD,
     .text = DD_STR("&Forward"),
     .name = DD_STR("history_forward"),
     .icon = PT_ICON_FORWARD,
     .keys = {UI_MOD_ALT | UI_KEY_RIGHT}},
	{.id = PT_CMD_REFRESH,
     .text = DD_STR("&Refresh"),
     .name = DD_STR("refresh"),
     .icon = PT_ICON_REFRESH,
     .keys = {UI_KEY_F1 + 4, UI_MOD_CTRL | 'R'}},
	{.id = PT_CMD_HOME, .text = DD_STR("&Home"), .name = DD_STR("home"), .icon = PT_ICON_HOME},
	{.id = PT_CMD_HISTORY_OPEN, .text = DD_STR("History Page"), .name = DD_STR("history_open"), .icon = PT_ICON_APP},
	{.id = PT_CMD_BOOKMARK_0,
     .text = DD_STR("Google"),
     .name = DD_STR("bookmarks_google"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_1,
     .text = DD_STR("Wikipedia"),
     .name = DD_STR("bookmarks_wikipedia"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_2,
     .text = DD_STR("BBC News"),
     .name = DD_STR("bookmarks_bbc_news"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_3,
     .text = DD_STR("Hacker News"),
     .name = DD_STR("bookmarks_hacker_news"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_4,
     .text = DD_STR("GitHub"),
     .name = DD_STR("bookmarks_github"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_5,
     .text = DD_STR("Stack Overflow"),
     .name = DD_STR("bookmarks_stack_overflow"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_6,
     .text = DD_STR("Reddit"),
     .name = DD_STR("bookmarks_reddit"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_BOOKMARK_7,
     .text = DD_STR("Diffractor"),
     .name = DD_STR("bookmarks_diffractor"),
     .icon = PT_ICON_APP,
     .tier = UI_AGENT_TIER_NETWORK},
	{.id = PT_CMD_CUT,
     .text = DD_STR("Cu&t"),
     .name = DD_STR("cut"),
     .icon = PT_ICON_CUT,
     .keys = {UI_MOD_CTRL | 'X'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = PT_CMD_COPY,
     .text = DD_STR("&Copy"),
     .name = DD_STR("copy"),
     .icon = PT_ICON_COPY,
     .keys = {UI_MOD_CTRL | 'C'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = PT_CMD_PASTE,
     .text = DD_STR("&Paste"),
     .name = DD_STR("paste"),
     .icon = PT_ICON_PASTE,
     .keys = {UI_MOD_CTRL | 'V'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = PT_CMD_ZOOM_OUT,
     .text = DD_STR("Zoom &out"),
     .name = DD_STR("zoom_out"),
     .icon = PT_ICON_ZOOM_OUT,
     .keys = {UI_MOD_CTRL | UI_KEY_MINUS, UI_MOD_CTRL | UI_KEY_SUBTRACT}},
	{.id = PT_CMD_ZOOM_RESET, .text = DD_STR("Reset &zoom"), .name = DD_STR("reset_zoom"), .keys = {UI_MOD_CTRL | '0'}},
	{.id = PT_CMD_ZOOM_IN,
     .text = DD_STR("Zoom &in"),
     .name = DD_STR("zoom_in"),
     .icon = PT_ICON_ZOOM_IN,
     .keys = {UI_MOD_CTRL | UI_KEY_EQUALS, UI_MOD_CTRL | UI_MOD_SHIFT | UI_KEY_EQUALS, UI_MOD_CTRL | UI_KEY_ADD}},
	{.id = PT_CMD_FULL_SCREEN,
     .text = DD_STR("&Full screen"),
     .name = DD_STR("full_screen"),
     .icon = PT_ICON_FULL_SCREEN,
     .keys = {UI_KEY_F1 + 10}},
	{.id = PT_CMD_FIND,
     .text = DD_STR("&Find..."),
     .name = DD_STR("find"),
     .icon = PT_ICON_FIND,
     .keys = {UI_MOD_CTRL | 'F'}},
	{.id = PT_CMD_FIND_NEXT,
     .text = DD_STR("Next match"),
     .name = DD_STR("find_next"),
     .icon = PT_ICON_NEXT,
     .keys = {UI_KEY_F1 + 2}},
	{.id = PT_CMD_FIND_PREV,
     .text = DD_STR("Previous match"),
     .name = DD_STR("find_prev"),
     .icon = PT_ICON_PREVIOUS,
     .keys = {UI_MOD_SHIFT | (UI_KEY_F1 + 2)}},
	{.id = PT_CMD_FIND_CLOSE, .text = DD_STR("Close find bar"), .name = DD_STR("find_close"), .icon = PT_ICON_CLOSE},
	{.id = PT_CMD_ABOUT,
     .text = DD_STR("&About Potato"),
     .name = DD_STR("about_potato"),
     .icon = PT_ICON_ABOUT,
     .role = UI_COMMAND_ROLE_ABOUT},
	{.id = PT_CMD_EXIT,
     .text = DD_STR("&Exit"),
     .name = DD_STR("exit"),
     .icon = PT_ICON_EXIT,
     .tier = UI_AGENT_TIER_REFUSED,
     .role = UI_COMMAND_ROLE_QUIT},
	{.id = PT_CMD_THEME_SYSTEM, .text = DD_STR("&System"), .name = DD_STR("theme_system"), .tier = UI_AGENT_TIER_WRITE},
	{.id = PT_CMD_THEME_LIGHT, .text = DD_STR("&Light"), .name = DD_STR("theme_light"), .tier = UI_AGENT_TIER_WRITE},
	{.id = PT_CMD_THEME_DARK, .text = DD_STR("&Dark"), .name = DD_STR("theme_dark"), .tier = UI_AGENT_TIER_WRITE},
};

_Static_assert(sizeof pt_commands / sizeof pt_commands[0] == PT_COMMAND_COUNT, "one state byte per command");

/* ---- Menus -------------------------------------------------------------------------------------------------- */

static const ui_menu_entry history_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_BACK},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_FORWARD},
	{.kind = UI_MENU_DYNAMIC, .command = PT_SEC_HISTORY_PAGES},
};

static const ui_menu_entry bookmarks_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_0}, {.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_1},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_2}, {.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_3},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_4}, {.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_5},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_6}, {.kind = UI_MENU_COMMAND, .command = PT_CMD_BOOKMARK_7},
};

static const ui_menu_entry appearance_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_THEME_SYSTEM},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_THEME_LIGHT},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_THEME_DARK},
};

static const ui_menu_entry main_menu_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_OPEN_FILE},
	{.kind = UI_MENU_DYNAMIC, .command = PT_SEC_NAVIGATION},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_HISTORY},
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_BOOKMARKS},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_HEADING, .text = DD_STR("Edit")},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_CUT},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_COPY},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_PASTE},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_HEADING, .text = DD_STR("Zoom")},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ZOOM_OUT},
	{.kind = UI_MENU_DYNAMIC, .command = PT_SEC_ZOOM_CURRENT},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ZOOM_IN},
	{.kind = UI_MENU_DYNAMIC, .command = PT_SEC_FULL_SCREEN},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_FIND},
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_APPEARANCE},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ABOUT},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_EXIT},
};

/* macOS global menu bar mirrors the main menu into standard top-level menus. */
static const ui_menu_entry file_menu_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_OPEN_FILE},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_EXIT},
};

static const ui_menu_entry edit_menu_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_CUT},   {.kind = UI_MENU_COMMAND, .command = PT_CMD_COPY},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_PASTE}, {.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_FIND},  {.kind = UI_MENU_SUBMENU, .menu = PT_MENU_APPEARANCE},
};

static const ui_menu_entry view_menu_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ZOOM_OUT},    {.kind = UI_MENU_COMMAND, .command = PT_CMD_ZOOM_RESET},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ZOOM_IN},     {.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_FULL_SCREEN},
};

static const ui_menu_entry help_menu_entries[] = {
	{.kind = UI_MENU_COMMAND, .command = PT_CMD_ABOUT},
};

static const ui_menu_entry global_bar_entries[] = {
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_FILE},      {.kind = UI_MENU_SUBMENU, .menu = PT_MENU_EDIT},
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_VIEW},      {.kind = UI_MENU_SUBMENU, .menu = PT_MENU_HISTORY},
	{.kind = UI_MENU_SUBMENU, .menu = PT_MENU_BOOKMARKS}, {.kind = UI_MENU_SUBMENU, .menu = PT_MENU_HELP},
};

static const ui_menu pt_menus[] = {
	{.id = PT_MENU_MAIN,
     .text = DD_STR("Settings and more"),
     .entries = main_menu_entries,
     .entry_count = (uint32_t)(sizeof main_menu_entries / sizeof main_menu_entries[0])},
	{.id = PT_MENU_HISTORY,
     .text = DD_STR("&History"),
     .entries = history_entries,
     .entry_count = (uint32_t)(sizeof history_entries / sizeof history_entries[0])},
	{.id = PT_MENU_BOOKMARKS,
     .text = DD_STR("&Bookmarks"),
     .entries = bookmarks_entries,
     .entry_count = (uint32_t)(sizeof bookmarks_entries / sizeof bookmarks_entries[0])},
	{.id = PT_MENU_BAR,
     .text = DD_STR("Menu bar"),
     .entries = global_bar_entries,
     .entry_count = (uint32_t)(sizeof global_bar_entries / sizeof global_bar_entries[0])},
	{.id = PT_MENU_FILE,
     .text = DD_STR("&File"),
     .entries = file_menu_entries,
     .entry_count = (uint32_t)(sizeof file_menu_entries / sizeof file_menu_entries[0])},
	{.id = PT_MENU_EDIT,
     .text = DD_STR("&Edit"),
     .entries = edit_menu_entries,
     .entry_count = (uint32_t)(sizeof edit_menu_entries / sizeof edit_menu_entries[0])},
	{.id = PT_MENU_VIEW,
     .text = DD_STR("&View"),
     .entries = view_menu_entries,
     .entry_count = (uint32_t)(sizeof view_menu_entries / sizeof view_menu_entries[0])},
	{.id = PT_MENU_HELP,
     .text = DD_STR("&Help"),
     .entries = help_menu_entries,
     .entry_count = (uint32_t)(sizeof help_menu_entries / sizeof help_menu_entries[0])},
	{.id = PT_MENU_APPEARANCE,
     .text = DD_STR("A&ppearance"),
     .entries = appearance_entries,
     .entry_count = (uint32_t)(sizeof appearance_entries / sizeof appearance_entries[0])},
};

void pt_tables_init(void)
{
	pt_app_state* a = pt_app();
	memset(&a->tables, 0, sizeof a->tables);
	a->tables.name = (dd_string)DD_STR("Potato");
	a->tables.command_count = PT_COMMAND_COUNT;
	a->tables.commands = pt_commands;
	a->tables.command_states = a->command_states;
	a->tables.menus = pt_menus;
	a->tables.menu_count = (uint32_t)(sizeof pt_menus / sizeof pt_menus[0]);
	a->tables.menu_bar = PT_MENU_BAR;
}

const ui_app_def* pt_tables(void)
{
	return &pt_app()->tables;
}

const ui_command* pt_command_named(const char* name)
{
	const size_t len = strlen(name);
	for (size_t i = 0; i < PT_COMMAND_COUNT; ++i)
	{
		if (pt_commands[i].name.len == len && memcmp(pt_commands[i].name.p, name, len) == 0)
		{
			return &pt_commands[i];
		}
	}
	return NULL;
}

/* ---- View definitions --------------------------------------------------------------------------------------- */

static const ui_slot main_slots[] = {
	{.slot = PT_SLOT_TITLE, .dock = UI_TOP},
	{.slot = PT_SLOT_FIND, .dock = UI_TOP, .hidden = 1},
	{.slot = PT_SLOT_PAGE, .dock = UI_FILL},
};

static const ui_def title_def[] = {
	{.kind = UI_ROW,
     .children = 3,
     .id = PT_ID_CAPTION,
     .height = PT_TITLE_BAR_HEIGHT,
     .pad_x = PT_TITLE_PAD,
     .gap = PT_TITLE_GAP,
     .state = offsetof(pt_title_view, caption),
     .flags = UI_CAPTION | UI_PANEL},
	{.kind = UI_PICTURE,
     .id = PT_ID_APP_ICON,
     .width = PT_LOGO_WIDTH,
     .height = 24,
     .state = offsetof(pt_title_view, app_icon)},
	{.kind = UI_COLUMN, .children = 1, .grow = 1},
	{.kind = UI_ROW, .children = 3, .width = PT_TOOLBAR_MAX_WIDTH, .gap = PT_TOOLBAR_GAP, .align = UI_ALIGN_CENTRE},
	{.kind = UI_ROW, .children = 4, .gap = PT_TOOLBAR_GAP},
	{.kind = UI_BUTTON,
     .id = PT_ID_BACK,
     .width = PT_NAV_WIDTH,
     .height = 36,
     .state = offsetof(pt_title_view, back),
     .icon = PT_ICON_BACK,
     .command = PT_CMD_BACK,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_FORWARD,
     .width = PT_NAV_WIDTH,
     .height = 36,
     .state = offsetof(pt_title_view, forward),
     .icon = PT_ICON_FORWARD,
     .command = PT_CMD_FORWARD,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_REFRESH,
     .width = PT_NAV_WIDTH,
     .height = 36,
     .state = offsetof(pt_title_view, refresh),
     .icon = PT_ICON_REFRESH,
     .command = PT_CMD_REFRESH,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_HOME,
     .width = PT_NAV_WIDTH,
     .height = 36,
     .state = offsetof(pt_title_view, home),
     .icon = PT_ICON_HOME,
     .command = PT_CMD_HOME,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_EDIT,
     .id = PT_ID_ADDRESS,
     .grow = 1,
     .state = offsetof(pt_title_view, address),
     .buffer = offsetof(pt_title_view, address_buf),
     .capacity = sizeof(((pt_title_view*)0)->address_buf),
     .extra = offsetof(pt_title_view, address_undo),
     .extra_capacity = sizeof(((pt_title_view*)0)->address_undo),
     .text = DD_STR("Address"),
     .style = UI_EDIT_PATH},
	{.kind = UI_BUTTON,
     .id = PT_ID_MENU_BTN,
     .width = PT_MENU_WIDTH,
     .height = 36,
     .state = offsetof(pt_title_view, menu_btn),
     .text = DD_STR("Settings and more"),
     .icon = PT_ICON_MORE,
     .group = PT_MENU_MAIN,
     .style = UI_BUTTON_MENU,
     .flags = UI_NO_FOCUS | UI_TOOLTIP | UI_BUTTON_ICON_ONLY},
	{.kind = UI_ROW,
     .children = 3,
     .id = PT_ID_WINDOW_BUTTONS,
     .gap = PT_CAPTION_GAP,
     .state = offsetof(pt_title_view, window_buttons)},
	{.kind = UI_BUTTON,
     .id = PT_ID_MINIMISE,
     .width = PT_CAPTION_BUTTON,
     .height = 36,
     .state = offsetof(pt_title_view, minimise),
     .icon = PT_ICON_MINIMISE,
     .command = UI_CMD_MINIMISE,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS},
	{.kind = UI_BUTTON,
     .id = PT_ID_MAXIMISE,
     .width = PT_CAPTION_BUTTON,
     .height = 36,
     .state = offsetof(pt_title_view, maximise),
     .buffer = offsetof(pt_title_view, maximise_label),
     .capacity = sizeof(((pt_title_view*)0)->maximise_label),
     .text = DD_STR("Maximise"),
     .icon = PT_ICON_MAXIMISE,
     .command = UI_CMD_MAXIMISE,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_CAPTION_CLOSE,
     .width = PT_CAPTION_BUTTON,
     .height = 36,
     .state = offsetof(pt_title_view, caption_close),
     .icon = PT_ICON_CLOSE,
     .command = UI_CMD_CLOSE,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS},
};

static const ui_def find_def[] = {
	{.kind = UI_ROW,
     .children = 6,
     .id = PT_ID_FIND_BAR,
     .pad_x = PT_FIND_PAD,
     .pad_y = 4,
     .gap = PT_FIND_GAP,
     .state = offsetof(pt_find_view, root),
     .flags = UI_PANEL},
	{.kind = UI_COLUMN, .children = 1, .grow = 1},
	{.kind = UI_EDIT,
     .id = PT_ID_FIND_EDIT,
     .width = 280,
     .align = UI_ALIGN_END,
     .state = offsetof(pt_find_view, edit),
     .buffer = offsetof(pt_find_view, find_buf),
     .capacity = sizeof(((pt_find_view*)0)->find_buf),
     .extra = offsetof(pt_find_view, find_undo),
     .extra_capacity = sizeof(((pt_find_view*)0)->find_undo),
     .text = DD_STR("Find in page"),
     .style = UI_EDIT_SEARCH},
	{.kind = UI_LABEL,
     .id = PT_ID_FIND_COUNT,
     .width = PT_FIND_COUNT_WIDTH,
     .state = offsetof(pt_find_view, count),
     .buffer = offsetof(pt_find_view, count_buf),
     .capacity = sizeof(((pt_find_view*)0)->count_buf)},
	{.kind = UI_LABEL,
     .id = PT_ID_FIND_TOTAL,
     .width = 36,
     .state = offsetof(pt_find_view, total),
     .buffer = offsetof(pt_find_view, total_buf),
     .capacity = sizeof(((pt_find_view*)0)->total_buf),
     .flags = UI_HIDDEN},
	{.kind = UI_BUTTON,
     .id = PT_ID_FIND_PREV,
     .width = PT_FIND_BUTTON,
     .height = 30,
     .state = offsetof(pt_find_view, prev),
     .icon = PT_ICON_PREVIOUS,
     .command = PT_CMD_FIND_PREV,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_FIND_NEXT,
     .width = PT_FIND_BUTTON,
     .height = 30,
     .state = offsetof(pt_find_view, next),
     .icon = PT_ICON_NEXT,
     .command = PT_CMD_FIND_NEXT,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
	{.kind = UI_BUTTON,
     .id = PT_ID_FIND_CLOSE,
     .width = PT_FIND_BUTTON,
     .height = 30,
     .state = offsetof(pt_find_view, close),
     .icon = PT_ICON_CLOSE,
     .command = PT_CMD_FIND_CLOSE,
     .style = UI_BUTTON_ICON,
     .flags = UI_NO_FOCUS | UI_TOOLTIP},
};

static const ui_def page_def[] = {
	{.kind = UI_COLUMN, .children = 1, .id = PT_ID_PAGE_ROOT, .grow = 1, .state = offsetof(pt_page_view, root)},
	{.kind = UI_CANVAS,
     .id = PT_ID_PAGE_CANVAS,
     .grow = 1,
     .align = UI_ALIGN_STRETCH,
     .state = offsetof(pt_page_view, canvas),
     .text = DD_STR("Web page"),
     .flags = UI_FOCUSABLE | UI_DROP},
};

/* ---- Dynamic menu sections and queries ---------------------------------------------------------------------- */

static uint32_t answer_navigation_menu(ui_view* view, ui_reply* reply)
{
	for (size_t i = 0; i < sizeof navigation_overflow / sizeof navigation_overflow[0]; ++i)
	{
		const uint32_t id = navigation_overflow[i];
		const ui_control* control = ui_state(view, id);
		if ((control->flags & UI_HIDDEN) == 0)
		{
			continue;
		}
		const ui_command* cmd = ui_app_command(pt_tables(), ui_def_find(view, id)->command);
		const uint8_t state = ui_app_command_state(pt_tables(), cmd->id);
		uint8_t keys[32];
		const ui_choice choice = {
			.text = cmd->text,
			.detail = ui_command_keys_text(cmd, dd_slice_u8_make(keys, sizeof keys)),
			.command = cmd->id,
			.icon = cmd->icon,
			.flags = (state & UI_COMMAND_DISABLED) != 0 ? UI_CHOICE_DISABLED : 0,
		};
		(void)ui_reply_choice(reply, &choice);
	}
	return UI_ANSWERED;
}

static uint32_t answer_history_menu(pt_app_state* a, ui_reply* reply)
{
	enum
	{
		MOST_SHOWN = 10
	};
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	size_t listed = 0;
	for (size_t i = a->history_count; i-- > 0 && listed < MOST_SHOWN;)
	{
		const dd_string url = dd_string_cstr(a->history[i].url);
		bool dup = false;
		for (size_t k = a->history_count - 1; k > i; --k)
		{
			if (dd_string_cstr(a->history[k].url).len == url.len && memcmp(a->history[k].url, url.p, url.len) == 0)
			{
				dup = true;
				break;
			}
		}
		if (dup)
		{
			continue;
		}
		if (listed == 0)
		{
			ui_choice sep;
			memset(&sep, 0, sizeof sep);
			sep.flags = UI_CHOICE_SEPARATOR;
			(void)ui_reply_choice(reply, &sep);
		}
		const dd_string raw_title = a->history[i].title[0] != 0 ? dd_string_cstr(a->history[i].title) : url;
		ui_choice ch;
		memset(&ch, 0, sizeof ch);
		ch.text = pt_menu_text(raw_title, &a->scratch);
		ch.item = (uint64_t)i;
		ch.command = PT_CMD_HISTORY_OPEN;
		ch.icon = PT_ICON_APP;
		(void)ui_reply_choice(reply, &ch);
		listed++;
	}
	dd_arena_restore(&a->scratch, mark);
	return UI_ANSWERED;
}

static uint32_t answer_zoom_current(const pt_app_state* a, ui_reply* reply)
{
	char label[32];
	uint8_t keys_buf[32];
	const int32_t pct = pt_zoom_levels[a->zoom_index];
	(void)snprintf(label, sizeof label, "%d%%", pct);
	const ui_command* cmd = &pt_commands[PT_CMD_ZOOM_RESET - 1];
	const dd_string keys = ui_command_keys_text(cmd, dd_slice_u8_make(keys_buf, sizeof keys_buf));
	ui_choice ch;
	memset(&ch, 0, sizeof ch);
	ch.text = dd_string_cstr(label);
	ch.detail = keys;
	ch.command = PT_CMD_ZOOM_RESET;
	(void)ui_reply_choice(reply, &ch);
	return UI_ANSWERED;
}

static uint32_t answer_full_screen_row(const pt_app_state* a, ui_reply* reply)
{
	uint8_t keys_buf[32];
	const ui_command* cmd = &pt_commands[PT_CMD_FULL_SCREEN - 1];
	const dd_string keys = ui_command_keys_text(cmd, dd_slice_u8_make(keys_buf, sizeof keys_buf));
	ui_choice ch;
	memset(&ch, 0, sizeof ch);
	ch.text = a->full_screen ? (dd_string)DD_STR("Exit &full screen") : (dd_string)DD_STR("&Full screen");
	ch.detail = keys;
	ch.command = PT_CMD_FULL_SCREEN;
	ch.icon = a->full_screen ? PT_ICON_EXIT_FULL : PT_ICON_FULL_SCREEN;
	(void)ui_reply_choice(reply, &ch);
	return UI_ANSWERED;
}

static uint32_t answer_why(const pt_app_state* a, uint32_t cmd_id, ui_reply* reply)
{
	switch ((pt_command)cmd_id)
	{
	case PT_CMD_BACK: (void)ui_reply_text(reply, (dd_string)DD_STR("No page before this one")); return UI_ANSWERED;
	case PT_CMD_FORWARD: (void)ui_reply_text(reply, (dd_string)DD_STR("No page after this one")); return UI_ANSWERED;
	case PT_CMD_CUT:
	case PT_CMD_COPY:
	case PT_CMD_PASTE:
	{
		const bool addr_foc = (a->title_view.address.control.live & UI_FOCUSED) != 0;
		const bool find_foc = (a->find_view.edit.control.live & UI_FOCUSED) != 0;
		if (!addr_foc && !find_foc)
		{
			(void)ui_reply_text(reply, (dd_string)DD_STR("No text box has the keyboard"));
		}
		else if ((pt_command)cmd_id == PT_CMD_PASTE)
		{
			(void)ui_reply_text(reply, (dd_string)DD_STR("Clipboard has no text"));
		}
		else
		{
			(void)ui_reply_text(reply, (dd_string)DD_STR("Nothing is selected"));
		}
		return UI_ANSWERED;
	}
	case PT_CMD_ZOOM_OUT:
		(void)ui_reply_text(reply, (dd_string)DD_STR("The page is as small as it goes"));
		return UI_ANSWERED;
	case PT_CMD_ZOOM_IN:
		(void)ui_reply_text(reply, (dd_string)DD_STR("The page is as large as it goes"));
		return UI_ANSWERED;
	case PT_CMD_OPEN_FILE:
	case PT_CMD_REFRESH:
	case PT_CMD_HOME:
	case PT_CMD_HISTORY_OPEN:
	case PT_CMD_BOOKMARK_0:
	case PT_CMD_BOOKMARK_1:
	case PT_CMD_BOOKMARK_2:
	case PT_CMD_BOOKMARK_3:
	case PT_CMD_BOOKMARK_4:
	case PT_CMD_BOOKMARK_5:
	case PT_CMD_BOOKMARK_6:
	case PT_CMD_BOOKMARK_7:
	case PT_CMD_ZOOM_RESET:
	case PT_CMD_FULL_SCREEN:
	case PT_CMD_FIND:
	case PT_CMD_FIND_NEXT:
	case PT_CMD_FIND_PREV:
	case PT_CMD_FIND_CLOSE:
	case PT_CMD_ABOUT:
	case PT_CMD_THEME_SYSTEM:
	case PT_CMD_THEME_LIGHT:
	case PT_CMD_THEME_DARK:
	case PT_CMD_EXIT: break;
	}
	return UI_DEFAULT;
}

static uint32_t answer_completions(const pt_app_state* a, dd_string query, ui_reply* reply)
{
	dd_string results[PT_MAX_SUGGESTIONS];
	const size_t n = pt_suggest_urls(a->history, a->history_count, query,
	                                 dd_slice_string_make(results, PT_MAX_SUGGESTIONS), NULL, NULL);
	for (size_t i = 0; i < n; ++i)
	{
		ui_choice ch;
		memset(&ch, 0, sizeof ch);
		ch.text = results[i];
		ch.flags = UI_CHOICE_WHOLE;
		(void)ui_reply_choice(reply, &ch);
	}
	return UI_ANSWERED;
}

/* ---- Title view callback ------------------------------------------------------------------------------------ */

static void sync_caption_button(pt_title_view* title)
{
	pf_window_info info;
	if ((pf_capabilities() & PF_CAP_DRAWN_CAPTION) == 0 || pf_window_get(PT_WINDOW_MAIN, &info) != DD_OK)
	{
		return;
	}
	const uint32_t icon = info.maximised ? PT_ICON_RESTORE : PT_ICON_MAXIMISE;
	if (title->maximise.icon != icon)
	{
		title->maximise.icon = icon;
		(void)ui_set_text(&title->view, PT_ID_MAXIMISE,
		                  info.maximised ? (dd_string)DD_STR("Restore") : (dd_string)DD_STR("Maximise"));
	}
}

static void load_title_icon(pt_app_state* a)
{
	draw_textures* textures = pf_textures();
	if (textures == NULL)
	{
		return;
	}
	dd_pack pack = dd_pack_alloc(a->alloc);
	const pf_image_block* image = NULL;
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	dd_status st = pf_image_app_icon(&pack, &a->scratch, &image);
	dd_arena_restore(&a->scratch, mark);
	if (st == DD_OK)
	{
		const dd_image_view pixels = pf_image_view(image);
		st = draw_textures_put(textures, pixels, &a->title_view.app_icon.texture);
		a->title_view.app_icon.size = (ld_size){pixels.width, pixels.height};
		dd_block_free(&image->header, a->alloc);
	}
	if (st != DD_OK)
	{
		sys_log_write(pf_log(), SYS_LOG_MESSAGE, (dd_string)DD_STR("Potato title icon"), dd_status_name(st));
	}
}

static uint32_t title_heard(void* ctx, ui_view* view, const ui_event* e, ui_reply* reply)
{
	pt_app_state* a = (pt_app_state*)ctx;
	switch ((ui_event_type)e->type)
	{
	case UI_EV_OPENED:
		load_title_icon(a);
		if ((pf_capabilities() & PF_CAP_DRAWN_CAPTION) == 0)
		{
			ui_show(view, PT_ID_WINDOW_BUTTONS, false);
		}
		sync_caption_button(&a->title_view);
		return UI_DONE;

	case UI_EV_CLOSED:
		if (a->title_view.app_icon.texture.generation != 0)
		{
			draw_textures_remove(pf_textures(), a->title_view.app_icon.texture);
			a->title_view.app_icon.texture = (draw_texture_ref){0};
		}
		return UI_DONE;

	case UI_EV_RESIZED:
	{
		sync_caption_button(&a->title_view);
		int32_t needed = 2 * PT_TITLE_PAD + PT_LOGO_WIDTH + PT_TITLE_GAP + PT_TOOLBAR_FIXED + PT_ADDRESS_TARGET;
		if ((a->title_view.window_buttons.control.flags & UI_HIDDEN) == 0)
		{
			needed += PT_TITLE_GAP + 3 * PT_CAPTION_BUTTON + 2 * PT_CAPTION_GAP;
		}
		for (size_t i = 0; i < sizeof navigation_overflow / sizeof navigation_overflow[0]; ++i)
		{
			ui_show(view, navigation_overflow[i], e->in.size.width >= (float)needed);
			needed -= PT_NAV_COST;
		}
		return UI_DONE;
	}

	case UI_EV_COMMIT:
		if (e->id == PT_ID_ADDRESS)
		{
			pt_navigate_typed(e->in.text);
			if (view->window != NULL)
			{
				ui_window_set_focus(view->window, &a->page_view.view);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_CANCEL:
		if (e->id == PT_ID_ADDRESS)
		{
			pt_restore_address();
			if (view->window != NULL)
			{
				ui_window_set_focus(view->window, &a->page_view.view);
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_FOCUS:
		pt_update_commands();
		if (e->in.value == 0 && e->id == PT_ID_ADDRESS)
		{
			pt_restore_address();
		}
		return UI_DONE;

	case UI_Q_COMPLETIONS:
		if (e->id == PT_ID_ADDRESS)
		{
			return answer_completions(a, e->in.text, reply);
		}
		return UI_DEFAULT;

	case UI_Q_MENU:
		if (e->in.value == PT_SEC_NAVIGATION)
		{
			return answer_navigation_menu(view, reply);
		}
		if (e->in.value == PT_SEC_HISTORY_PAGES)
		{
			return answer_history_menu(a, reply);
		}
		if (e->in.value == PT_SEC_ZOOM_CURRENT)
		{
			return answer_zoom_current(a, reply);
		}
		if (e->in.value == PT_SEC_FULL_SCREEN)
		{
			return answer_full_screen_row(a, reply);
		}
		return UI_DEFAULT;

	case UI_Q_WHY: return answer_why(a, (uint32_t)e->id, reply);

	case UI_Q_TOOLTIP:
		if (e->id == PT_ID_MAXIMISE && a->title_view.maximise_label[0] != 0)
		{
			(void)ui_reply_text(reply, dd_string_cstr(a->title_view.maximise_label));
			return UI_ANSWERED;
		}
		if (e->id == PT_ID_MENU_BTN)
		{
			const bool has_global = (pf_capabilities() & PF_CAP_GLOBAL_MENU) != 0;
			(void)ui_reply_text(reply, has_global ? (dd_string)DD_STR("Settings and more")
			                                      : (dd_string)DD_STR("Settings and more (Alt+F)"));
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_EV_COMMAND:
		if (pt_run_command(e->id, e->item))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_KEY:
		if (e->in.input.kind == UI_IN_KEY_DOWN && pt_handle_key(e->in.input.key, e->in.input.mods))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PRESS:
	case UI_EV_TOGGLE:
	case UI_EV_CHANGE:
	case UI_EV_SELECT:
	case UI_EV_OPEN:
	case UI_EV_EXPAND:
	case UI_EV_COLLAPSE:
	case UI_EV_RENAME:
	case UI_EV_DROP:
	case UI_EV_CONTEXT:
	case UI_EV_RANGE:
	case UI_EV_CLOSE:
	case UI_EV_MOVE:
	case UI_EV_SORT:
	case UI_EV_COLUMN_RESIZE:
	case UI_EV_LINK:
	case UI_EV_CODE_LINK_HOVER:
	case UI_EV_VIEW:
	case UI_Q_PICTURE:
	case UI_Q_DRAG:
	case UI_Q_DROP:
	case UI_Q_CLOSE:
	case UI_Q_LINE:
	case UI_Q_CODE_LINK:
	case UI_Q_SNAPSHOT:
	case UI_Q_VALIDATE:
	case UI_Q_CELL:
	case UI_EV_PAINT:
	case UI_EV_POINTER:
	case UI_EV_TEXT:
	case UI_EV_STEP:
	case UI_EV_THEME:
	case UI_EV_SCALE:
	case UI_EV_POSTED:
	case UI_EV_TIMER: break;
	}
	return UI_DEFAULT;
}

/* ---- Find view callback ------------------------------------------------------------------------------------- */

static uint32_t find_heard(void* ctx, ui_view* view, const ui_event* e, ui_reply* reply)
{
	pt_app_state* a = (pt_app_state*)ctx;
	switch ((ui_event_type)e->type)
	{
	case UI_EV_RESIZED:
	{
		const float needed = 2 * PT_FIND_PAD + 4 * PT_FIND_GAP + 3 * PT_FIND_BUTTON + PT_FIND_COUNT_WIDTH +
		                     PT_FIND_EDIT_TARGET;
		const bool compact = e->in.size.width < needed;
		ui_show(view, PT_ID_FIND_COUNT, !compact);
		ui_show(view, PT_ID_FIND_TOTAL, compact);
		return UI_DONE;
	}

	case UI_EV_COMMAND:
		if (pt_run_command(e->id, e->item))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_KEY:
		if (e->in.input.kind == UI_IN_KEY_DOWN && pt_handle_key(e->in.input.key, e->in.input.mods))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_CHANGE:
		if (e->id == PT_ID_FIND_EDIT)
		{
			pt_page_find(&a->page, e->in.text);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_COMMIT:
		if (e->id == PT_ID_FIND_EDIT)
		{
			pt_find_step(true);
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_CANCEL:
		if (e->id == PT_ID_FIND_EDIT)
		{
			pt_close_find();
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_FOCUS: pt_update_commands(); return UI_DONE;

	case UI_Q_WHY: return answer_why(a, (uint32_t)e->id, reply);

	case UI_EV_PRESS:
	case UI_EV_TOGGLE:
	case UI_EV_SELECT:
	case UI_EV_OPEN:
	case UI_EV_EXPAND:
	case UI_EV_COLLAPSE:
	case UI_EV_RENAME:
	case UI_EV_DROP:
	case UI_EV_CONTEXT:
	case UI_EV_RANGE:
	case UI_EV_CLOSE:
	case UI_EV_MOVE:
	case UI_EV_SORT:
	case UI_EV_COLUMN_RESIZE:
	case UI_EV_LINK:
	case UI_EV_CODE_LINK_HOVER:
	case UI_EV_VIEW:
	case UI_Q_PICTURE:
	case UI_Q_TOOLTIP:
	case UI_Q_MENU:
	case UI_Q_COMPLETIONS:
	case UI_Q_DRAG:
	case UI_Q_DROP:
	case UI_Q_CLOSE:
	case UI_Q_LINE:
	case UI_Q_CODE_LINK:
	case UI_Q_SNAPSHOT:
	case UI_Q_VALIDATE:
	case UI_Q_CELL:
	case UI_EV_PAINT:
	case UI_EV_POINTER:
	case UI_EV_TEXT:
	case UI_EV_STEP:
	case UI_EV_OPENED:
	case UI_EV_CLOSED:
	case UI_EV_THEME:
	case UI_EV_SCALE:
	case UI_EV_POSTED:
	case UI_EV_TIMER: break;
	}
	return UI_DEFAULT;
}

/* ---- Page view callback ------------------------------------------------------------------------------------- */

static void handle_page_headers_post(pt_app_state* a, dd_view_u8 payload);
static void handle_page_done_post(pt_app_state* a, dd_view_u8 payload);
static void handle_page_failed_post(pt_app_state* a, dd_view_u8 payload);
static void take_parked_page(pt_app_state* a);

static uint32_t page_heard(void* ctx, ui_view* view, const ui_event* e, ui_reply* reply)
{
	pt_app_state* a = (pt_app_state*)ctx;
	switch ((ui_event_type)e->type)
	{
	case UI_EV_OPENED:
		if (a->eval.active)
		{
			(void)ui_view_timer(view, PT_TIMER_EVAL, 100);
		}
		/* Requests made before the view was shown wait for its sweep. */
		pt_views_watch_resources();
		return UI_DONE;

	case UI_EV_CLOSED:
		/* Closing stops the view's timers. */
		a->resource_timer = false;
		return UI_DONE;

	case UI_EV_RESIZED:
		/* The caption's own bounds do not change when only the window's height changes. */
		sync_caption_button(&a->title_view);
		ui_update(view, PT_ID_PAGE_CANVAS);
		return UI_DONE;

	case UI_EV_PAINT:
		if (e->id == PT_ID_PAGE_CANVAS)
		{
			pt_page_paint(&a->page, &e->in.paint);
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_EV_POINTER:
		if (e->id == PT_ID_PAGE_CANVAS)
		{
			if (e->in.input.kind == UI_IN_POINTER_DOWN && view->window != NULL)
			{
				(void)ui_focus(view, PT_ID_PAGE_CANVAS);
			}
			if (pt_page_pointer(&a->page, &e->in.input, &a->page_view.canvas))
			{
				return UI_DONE;
			}
		}
		return UI_DEFAULT;

	case UI_Q_DROP:
		if (e->id == PT_ID_PAGE_CANVAS && e->in.drop.paths.len != 0)
		{
			ui_reply_effect(reply, UI_EFFECT_COPY);
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_EV_DROP:
		if (e->id == PT_ID_PAGE_CANVAS && e->in.drop.paths.len != 0)
		{
			pt_navigate(e->in.drop.paths.p[0], false);
			ui_reply_effect(reply, UI_EFFECT_COPY);
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_Q_SNAPSHOT:
		if (e->id == PT_ID_PAGE_CANVAS)
		{
			ui_access_node node;
			memset(&node, 0, sizeof node);
			node.key = 1;
			node.name = a->page_title[0] != 0 ? dd_string_cstr(a->page_title) : (dd_string)DD_STR("Potato");
			node.value = dd_string_cstr(a->current_url);
			node.bounds = (ld_rectf){0.0f, 0.0f, a->page_view.canvas.control.bounds.width,
			                         a->page_view.canvas.control.bounds.height};
			node.role = (uint32_t)UI_ROLE_DOCUMENT;
			node.parent = UINT32_MAX;
			(void)ui_reply_node(reply, &node);
			return UI_ANSWERED;
		}
		return UI_DEFAULT;

	case UI_EV_POSTED:
		switch (e->in.posted.token)
		{
		case PT_POST_RESOURCE: pt_host_handle_resource_post(e->in.posted.payload); return UI_DONE;
		case PT_POST_OPEN_FILE:
		{
			const pf_paths_block* paths = pf_paths_check(e->in.posted.payload);
			if (paths != NULL && (paths->flags & PF_PATHS_CANCELLED) == 0 && pf_paths_count(paths) > 0)
			{
				pt_navigate(pf_paths_at(paths, 0), false);
			}
			return UI_DONE;
		}
		case PT_POST_PAGE_HEADERS: handle_page_headers_post(a, e->in.posted.payload); return UI_DONE;
		case PT_POST_PAGE_DONE: handle_page_done_post(a, e->in.posted.payload); return UI_DONE;
		case PT_POST_PAGE_FAILED: handle_page_failed_post(a, e->in.posted.payload); return UI_DONE;
		default: break;
		}
		return UI_DEFAULT;

	case UI_EV_TIMER:
		if (e->id == PT_TIMER_EVAL)
		{
			pt_eval_tick();
			return UI_DONE;
		}
		if (e->id == PT_TIMER_RESOURCES)
		{
			take_parked_page(a);
			if (!pt_host_deliver_resources() && !a->page_loading)
			{
				(void)ui_view_timer(view, PT_TIMER_RESOURCES, 0);
				a->resource_timer = false;
			}
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_FOCUS: pt_update_commands(); return UI_DONE;

	case UI_EV_COMMAND:
		if (pt_run_command(e->id, e->item))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_KEY:
		if (e->in.input.kind == UI_IN_KEY_DOWN && pt_handle_key(e->in.input.key, e->in.input.mods))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_PRESS:
	case UI_EV_TOGGLE:
	case UI_EV_CHANGE:
	case UI_EV_COMMIT:
	case UI_EV_CANCEL:
	case UI_EV_SELECT:
	case UI_EV_OPEN:
	case UI_EV_EXPAND:
	case UI_EV_COLLAPSE:
	case UI_EV_RENAME:
	case UI_EV_CONTEXT:
	case UI_EV_RANGE:
	case UI_EV_CLOSE:
	case UI_EV_MOVE:
	case UI_EV_SORT:
	case UI_EV_COLUMN_RESIZE:
	case UI_EV_LINK:
	case UI_EV_CODE_LINK_HOVER:
	case UI_EV_VIEW:
	case UI_Q_PICTURE:
	case UI_Q_TOOLTIP:
	case UI_Q_MENU:
	case UI_Q_COMPLETIONS:
	case UI_Q_WHY:
	case UI_Q_DRAG:
	case UI_Q_CLOSE:
	case UI_Q_LINE:
	case UI_Q_CODE_LINK:
	case UI_Q_VALIDATE:
	case UI_Q_CELL:
	case UI_EV_TEXT:
	case UI_EV_STEP:
	case UI_EV_THEME:
	case UI_EV_SCALE: break;
	}
	return UI_DEFAULT;
}

static void handle_page_headers_post(pt_app_state* a, dd_view_u8 payload)
{
	if (payload.len != sizeof(pt_page_headers_msg))
	{
		return;
	}
	pt_page_headers_msg m;
	memcpy(&m, payload.p, sizeof m);
	if (m.token != a->load_token)
	{
		return;
	}
	if (a->eval.active)
	{
		char msg[512];
		(void)snprintf(msg, sizeof msg, "Navigation headers: HTTP %d, length=%llu: %.256s", m.status,
		               (unsigned long long)m.content_length, a->current_url);
		pt_eval_log(dd_string_cstr(msg));
	}
}

static void handle_page_done_post(pt_app_state* a, dd_view_u8 payload)
{
	if (payload.len < sizeof(pt_page_done_header))
	{
		return;
	}
	const dd_block* blk = dd_block_check(payload, PT_PAGE_DONE_MAGIC, PT_PAGE_DONE_VERSION);
	if (blk == NULL)
	{
		return;
	}
	const pt_page_done_header* h = (const pt_page_done_header*)(const void*)blk;
	if (h->token != a->load_token)
	{
		return;
	}
	a->pending_http_id = 0;
	a->page_loading = false;

	const dd_string asked = dd_block_string(blk, h->asked_url);
	const dd_string landed = dd_block_string(blk, h->landed_url);
	const dd_string ctype = dd_block_string(blk, h->content_type);
	const dd_view_u8 body = dd_block_bytes(blk, h->body);
	const dd_string err = dd_block_string(blk, h->error);

	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string final_url = pt_redirected_url(asked, landed, &a->scratch);

	if (err.len != 0 || body.len == 0)
	{
		if (a->eval.active)
		{
			char msg[1024];
			(void)snprintf(msg, sizeof msg, "Navigation failed: %.*s: %.*s", (int)final_url.len,
			               (const char*)final_url.p, (int)(err.len != 0 ? err.len : 16),
			               err.len != 0 ? (const char*)err.p : "empty response");
			pt_eval_log(dd_string_cstr(msg));
		}
		pt_page_load_html(&a->page, final_url,
		                  pt_plain_text_page(err.len != 0 ? err : (dd_string)DD_STR("(empty response)"),
		                                     (dd_string)DD_STR("text/plain"), &a->scratch),
		                  (dd_string)DD_STR("text/html; charset=utf-8"), dd_string_make(NULL, 0), -1);
		a->eval.page_loaded = true;
		dd_arena_restore(&a->scratch, mark);
		return;
	}

	if (a->eval.active)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "Navigation loaded: %zu bytes, type=%.*s", body.len, (int)ctype.len,
		               ctype.p != NULL ? (const char*)ctype.p : "");
		pt_eval_log(dd_string_cstr(msg));
	}

	if (!dd_string_eq(final_url, asked))
	{
		if (a->eval.active)
		{
			char msg[1024];
			(void)snprintf(msg, sizeof msg, "Navigation redirected: %.*s", (int)final_url.len,
			               (const char*)final_url.p);
			pt_eval_log(dd_string_cstr(msg));
		}
		const size_t ulen = final_url.len < PT_URL_CAP - 1 ? final_url.len : PT_URL_CAP - 1;
		memcpy(a->current_url, final_url.p, ulen);
		a->current_url[ulen] = 0;
		(void)ui_set_text(&a->title_view.view, PT_ID_ADDRESS, dd_string_make((const uint8_t*)a->current_url, ulen));
		if (a->history_pos < a->history_count && dd_string_eq(dd_string_cstr(a->history[a->history_pos].url), asked))
		{
			memcpy(a->history[a->history_pos].url, a->current_url, ulen + 1);
		}
	}
	else
	{
		const size_t ulen = final_url.len < PT_URL_CAP - 1 ? final_url.len : PT_URL_CAP - 1;
		memcpy(a->current_url, final_url.p, ulen);
		a->current_url[ulen] = 0;
	}

	dd_string doc_url;
	dd_string frag;
	pt_split_fragment(final_url, &doc_url, &frag);
	const int32_t restore = a->pending_restore;
	a->pending_restore = -1;
	if (pt_is_plain_text(ctype))
	{
		const dd_string html = pt_plain_text_page(dd_string_make(body.p, body.len), ctype, &a->scratch);
		pt_page_load_html(&a->page, doc_url, html, (dd_string)DD_STR("text/html; charset=utf-8"), frag, restore);
	}
	else
	{
		pt_page_load_html(&a->page, doc_url, dd_string_make(body.p, body.len), ctype, frag, restore);
	}
	a->eval.page_loaded = true;
	dd_arena_restore(&a->scratch, mark);
}

/* A download whose page could not be handed over: the load ends with its error, as a page that failed. */
static void handle_page_failed_post(pt_app_state* a, dd_view_u8 payload)
{
	uint64_t token = 0;
	if (payload.len != sizeof token)
	{
		return;
	}
	memcpy(&token, payload.p, sizeof token);
	if (token != a->load_token)
	{
		return;
	}
	a->pending_http_id = 0;
	a->page_loading = false;

	const dd_string url = a->history_pos < a->history_count ? dd_string_cstr(a->history[a->history_pos].url)
	                                                        : dd_string_cstr(a->current_url);
	const dd_string err = (dd_string)DD_STR("The page could not be handed over: out of memory.");
	if (a->eval.active)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "Navigation failed: %.*s: %.*s", (int)url.len, (const char*)url.p, (int)err.len,
		               (const char*)err.p);
		pt_eval_log(dd_string_cstr(msg));
	}
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	pt_page_load_html(&a->page, url, pt_plain_text_page(err, (dd_string)DD_STR("text/plain"), &a->scratch),
	                  (dd_string)DD_STR("text/html; charset=utf-8"), dd_string_make(NULL, 0), -1);
	a->eval.page_loaded = true;
	dd_arena_restore(&a->scratch, mark);
}

/* The ending of a page download whose post was refused, taken up by the resource sweep: heard as its post would be. */
static void take_parked_page(pt_app_state* a)
{
	const dd_block* blk = NULL;
	uint64_t token = 0;
	if (!pt_page_take_parked(&blk, &token))
	{
		return;
	}
	if (blk != NULL)
	{
		handle_page_done_post(a, dd_view_u8_make((const uint8_t*)blk, blk->size));
		dd_block_free(blk, a->alloc);
	}
	else
	{
		handle_page_failed_post(a, dd_view_of(&token, sizeof token));
	}
}

/* ---- Window callback & attaching views ---------------------------------------------------------------------- */

uint32_t pt_window_callback(void* ctx, ui_window* w, const ui_event* e, ui_reply* reply)
{
	(void)ctx;
	(void)w;
	(void)reply;
	switch ((ui_event_type)e->type)
	{
	case UI_EV_COMMAND:
		if (pt_run_command(e->id, e->item))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_EV_KEY:
		if (e->in.input.kind == UI_IN_KEY_DOWN && pt_handle_key(e->in.input.key, e->in.input.mods))
		{
			return UI_DONE;
		}
		return UI_DEFAULT;

	case UI_Q_CLOSE: pt_set_full_screen(false); return UI_DEFAULT;

	case UI_EV_PRESS:
	case UI_EV_TOGGLE:
	case UI_EV_CHANGE:
	case UI_EV_COMMIT:
	case UI_EV_CANCEL:
	case UI_EV_SELECT:
	case UI_EV_OPEN:
	case UI_EV_EXPAND:
	case UI_EV_COLLAPSE:
	case UI_EV_RENAME:
	case UI_EV_DROP:
	case UI_EV_CONTEXT:
	case UI_EV_RANGE:
	case UI_EV_CLOSE:
	case UI_EV_MOVE:
	case UI_EV_SORT:
	case UI_EV_COLUMN_RESIZE:
	case UI_EV_LINK:
	case UI_EV_CODE_LINK_HOVER:
	case UI_EV_VIEW:
	case UI_Q_PICTURE:
	case UI_Q_TOOLTIP:
	case UI_Q_MENU:
	case UI_Q_COMPLETIONS:
	case UI_Q_WHY:
	case UI_Q_DRAG:
	case UI_Q_DROP:
	case UI_Q_LINE:
	case UI_Q_CODE_LINK:
	case UI_Q_SNAPSHOT:
	case UI_Q_VALIDATE:
	case UI_Q_CELL:
	case UI_EV_PAINT:
	case UI_EV_POINTER:
	case UI_EV_TEXT:
	case UI_EV_STEP:
	case UI_EV_OPENED:
	case UI_EV_CLOSED:
	case UI_EV_RESIZED:
	case UI_EV_FOCUS:
	case UI_EV_THEME:
	case UI_EV_SCALE:
	case UI_EV_POSTED:
	case UI_EV_TIMER: break;
	}
	return UI_DEFAULT;
}

void pt_views_watch_resources(void)
{
	pt_app_state* a = pt_app();
	if (!a->resource_timer && ui_view_timer(&a->page_view.view, PT_TIMER_RESOURCES, PT_RESOURCE_SWEEP_MS) == DD_OK)
	{
		a->resource_timer = true;
	}
}

dd_status pt_views_attach(ui_window* w)
{
	pt_app_state* a = pt_app();
	ui_window_set_slots(w, (ui_slot_list){main_slots, sizeof main_slots / sizeof main_slots[0]});

	memset(&a->title_view, 0, sizeof a->title_view);
	a->title_view.view.def = title_def;
	a->title_view.view.count = (uint32_t)(sizeof title_def / sizeof title_def[0]);
	a->title_view.view.size = (uint32_t)sizeof a->title_view;
	a->title_view.view.name = (dd_string)DD_STR("title_bar");
	(void)snprintf(a->title_view.address_buf, sizeof a->title_view.address_buf, "about:blank");

	memset(&a->find_view, 0, sizeof a->find_view);
	a->find_view.view.def = find_def;
	a->find_view.view.count = (uint32_t)(sizeof find_def / sizeof find_def[0]);
	a->find_view.view.size = (uint32_t)sizeof a->find_view;
	a->find_view.view.name = (dd_string)DD_STR("find_bar");

	memset(&a->page_view, 0, sizeof a->page_view);
	a->page_view.view.def = page_def;
	a->page_view.view.count = (uint32_t)(sizeof page_def / sizeof page_def[0]);
	a->page_view.view.size = (uint32_t)sizeof a->page_view;
	a->page_view.view.name = (dd_string)DD_STR("page");
	a->page_view.canvas.wants = (uint32_t)(UI_CANVAS_POINTER | UI_CANVAS_HOVER | UI_CANVAS_WHEEL | UI_CANVAS_SNAPSHOT);

	dd_status st = ui_window_set_view(w, PT_SLOT_TITLE, &a->title_view.view, title_heard, a);
	if (st != DD_OK)
	{
		return st;
	}
	st = ui_window_set_view(w, PT_SLOT_FIND, &a->find_view.view, find_heard, a);
	if (st != DD_OK)
	{
		return st;
	}
	st = ui_window_set_view(w, PT_SLOT_PAGE, &a->page_view.view, page_heard, a);
	if (st != DD_OK)
	{
		return st;
	}
	pt_update_commands();
	return DD_OK;
}
