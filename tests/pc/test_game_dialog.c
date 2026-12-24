/* The title's other dialogs (pc/vrtitle/patches/0021, native/pw_game_dialog.h): a window the game waits on that isn't
 * a message box. The lines are Wine's own trace from players' reports, run through the title loop's steps as
 * wine64_main.c takes them each tick (0013's message box first, then the kit's dialog check and 0021's notice), with
 * the kit's dialog check coming up when the report's "PW_WINE64 dialog box up" did.
 *   cc ... -DOLD: the title before 0021 (only the message boxes), so the checks the change is for fail
 *   cc ... -DBEFORE_0022 with 0021's header: the window's text isn't in the notice, so 727's checks fail */
#include "pw_message_box.h"
#ifndef OLD
#include "pw_game_dialog.h"
#endif
#include <assert.h>

static int checks, failed;
#define CHECK(what, ok) do { checks++; if (!(ok)) { failed++; printf("FAIL %s\n", what); } } while (0)

typedef struct { uint64_t ms; const char *line; } Line;
typedef struct {
    int notices, keys, escapes, enters, by_time;
    int open_at_end;  /* L3 + R3 still answers a window at the run's end, rather than opening the menu */
    char first[600];
} Run;

/* Silent Hill 3 VR 721 (1.4.10): SH3QuestVR.exe asks for the Silent Hill 3 folder, then "dialog box up keys=1" and
 * frames_put=3 shown=0 until Kill App, 2 minutes on. */
static const Line folder_721[] = {
    { 1000, "0024:trace:loaddll:build_module Loaded L\"C:\\\\windows\\\\system32\\\\comctl32.dll\" at 0000008DFC760000: builtin" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOG 15, 40, 216, 195, 0" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  STYLE 0x00cc00c4" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  EXSTYLE 0x00000000" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"Browse for Folder\"" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  FONT 8, L\"MS Shell Dlg\", 0, FALSE" },
    { 1001, "0024:trace:dialog:DIALOG_CreateIndirect units = 6,13" },
    { 1002, "0024:trace:dialog:DIALOG_CreateControls32  BEGIN" },
    { 1002, "0024:trace:dialog:DIALOG_GetControl32     L\"Static\" L\"\" 14146, 5, 8, 198, 24, 50020000, 00000000, 00000000" },
    { 1003, "0024:trace:dialog:DIALOG_GetControl32     L\"Static\" L\"\" 14147, 5, 25, 198, 12, 50020000, 00000000, 00000000" },
    { 1004, "0024:trace:dialog:DIALOG_GetControl32     L\"Static\" L\"Folder:\" 14148, 5, 156, 40, 12, 50020000, 00000000, 00000000" },
    { 1005, "0024:trace:dialog:DIALOG_GetControl32     L\"SysTreeView32\" L\"\" 14145, 5, 38, 205, 105, 5081000f, 00000000, 00000000" },
    { 1007, "0024:trace:dialog:DIALOG_GetControl32     L\"Edit\" L\"\" 14149, 46, 154, 164, 14, 50830000, 00000000, 00000000" },
    { 1008, "0024:trace:dialog:DIALOG_GetControl32     L\"Button\" L\"&Make New Folder\" 14150, 5, 176, 95, 14, 50030000, 00000000, 00000000" },
    { 1009, "0024:trace:dialog:DIALOG_GetControl32     L\"Button\" L\"OK\" 1, 105, 176, 50, 14, 50030001, 00000000, 00000000" },
    { 1010, "0024:trace:dialog:DIALOG_GetControl32     L\"Button\" L\"Cancel\" 2, 160, 176, 50, 14, 50030000, 00000000, 00000000" },
    { 1011, "0024:trace:dialog:DIALOG_CreateControls32  END" },
    { 1011, "0024:fixme:shell:BrsFolder_OnCreate flags BIF_NEWDIALOGSTYLE partially implemented" },
    { 0, NULL },
};

/* Borderlands 2 VR 722 (1.4.10): the game's own box; its text came as a notification and time answered it */
static const Line box_722[] = {
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOG 100, 80, 216, 168, 0" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  STYLE 0x90c801c0" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"\"" },
    { 1000, "0024:trace:dialog:DIALOG_ParseTemplate32  FONT: Using message box font" },
    { 1001, "0024:trace:dialog:DIALOG_GetControl32     L\"Button\" L\"OK\" 1, 248, 56, 50, 14, 50010000, 00000000, 00000000" },
    { 1008, "0024:trace:msgbox:MSGBOX_OnInit L\"No optimal timer widgets have installed the explicit log in storage, title exiting down.\"" },
    { 0, NULL },
};

/* RoboCop: Rogue City 727 (1.4.10): a 200x80 "Dialog" with a read-only Edit field and OK, 40 ms after Unreal loaded
 * Engine/.../Steamv153/Win64/steam_api64.dll, then "dialog box up keys=1" and frames_put=4 shown=0 last=548x178 to the
 * end. Its +dialog lines as the report has them; the +resource and +edit lines are how Wine 11.17 prints them
 * (ntdll/resource.c LdrFindResource_U, user32/edit.c EDIT_WM_SetText), with a stand-in module and text: what the
 * game's are is what 727's log didn't say. */
static const Line robocop_727[] = {
    { 1000, "0024:trace:loaddll:build_module Loaded L\"Z:\\\\data\\\\ghostvr\\\\pc\\\\steam-1681430\\\\Game\\\\Binaries\\\\Win64\\\\RoboCop-Win64-Shipping.exe\" at 0000000140000000: native" },
    { 2000, "0024:trace:resource:LdrFindResource_U module 0000000140000000 type #0018 name #0001 lang 0000 level 3" },
    { 2000, "0024:trace:resource:find_entry_by_id root 0000000141000000 dir 0000000141000010 id 0018 ret 0000000141000020" },
    { 2001, "0024:trace:resource:LdrFindResource_U module 0000000140000000 type #0005 name #0065 lang 0000 level 3" },
    { 2001, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOGEX 0, 0, 200, 80, 0" },
    { 2001, "0024:trace:dialog:DIALOG_ParseTemplate32  STYLE 0x82cc08cb" },
    { 2001, "0024:trace:dialog:DIALOG_ParseTemplate32  EXSTYLE 0x00000000" },
    { 2001, "0024:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"Dialog\"" },
    { 2001, "0024:trace:dialog:DIALOG_ParseTemplate32  FONT 8, L\"MS Shell Dlg\", 400, FALSE" },
    { 2002, "0024:trace:dialog:DIALOG_CreateIndirect units = 6,13" },
    { 2003, "0024:trace:dialog:DIALOG_CreateControls32  BEGIN" },
    { 2003, "0024:trace:dialog:DIALOG_GetControl32     L\"Edit\" L\"\" 1005, 15, 15, 170, 20, 50310ac4, 00000000, 00000000" },
    { 2004, "0024:trace:loaddll:build_module Loaded L\"C:\\\\windows\\\\winsxs\\\\amd64_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982_none_deadbeef\\\\comctl32.dll\" at 0000008DFC1D0000: builtin" },
    { 2011, "0024:trace:dialog:DIALOG_GetControl32     L\"Button\" L\"OK\" 1000, 150, 50, 50, 14, 50010001, 00000000, 00000000" },
    { 2011, "0024:trace:dialog:DIALOG_CreateControls32  END" },
    { 2012, "0024:trace:edit:EditWndProc_common hwnd=0x10062 msg=c (WM_SETTEXT) wparam=0 lparam=1017d9f000" },
    { 2012, "0024:trace:edit:EDIT_WM_SetText L\"Stand-in: what the game puts in the field.\\r\\nA second line, \\\"quoted\\\".\"" },
    { 2013, "0024:trace:edit:EditWndProc_common hwnd=0x10062 msg=c (WM_SETTEXT) -- 0x00000001" },
    { 0, NULL },
};

/* The loop's steps over a run: Wine's lines at their times, the kit's dialog check up from up_ms to gone_ms (0 = never),
 * the box's own end line when its answer comes (gone_on_key), L3 + R3 at press_ms (0 = never), keys: the kit's dialog
 * keys are on. */
static Run simulate(const Line *lines, uint64_t up_ms, uint64_t gone_ms, int gone_on_key, uint64_t press_ms, int keys,
                    uint64_t end_ms)
{
    static PwMessageBox message_box;
    unsigned box_seen = 0;
    int box_open = 0, box_go = 0, dialog_seen = 0, pressed_once = 0;
    size_t next = 0;
    Run run = {0};
#ifndef OLD
    static PwGameDialog game_dialog;
    unsigned dialog_told = 0;
    uint64_t dialog_since = 0;
    int dialog_other = 0;

    memset(&game_dialog, 0, sizeof(game_dialog));
#endif
    memset(&message_box, 0, sizeof(message_box));
    for (uint64_t now = 0; now <= end_ms; now += 16) {
        for (; lines[next].line && lines[next].ms <= now; next++) {
            (void)pw_message_box_line(&message_box, lines[next].line, lines[next].ms);
#ifndef OLD
            (void)pw_game_dialog_line(&game_dialog, lines[next].line);
#endif
        }
        { /* 0013's block */
            char notice[600] = "";
            int key;
#ifdef OLD
            const int other = 0;
#else
            const int other = !message_box.thread[0] && dialog_other;
#endif
            if (message_box.serial != box_seen) {
                box_seen = message_box.serial;
                if (message_box.thread[0]) pw_message_box_notice(&message_box, notice, sizeof(notice));
            }
            box_open = message_box.thread[0] != 0 || other;
            key = other ? (box_go ? PW_MESSAGE_BOX_ESCAPE : 0) : pw_message_box_key(&message_box, now, box_go);
            if (notice[0] && !run.notices++) snprintf(run.first, sizeof(run.first), "%s", notice);
            if (key) {
                run.keys++;
                run.escapes += key == PW_MESSAGE_BOX_ESCAPE;
                run.enters += key == PW_MESSAGE_BOX_ENTER;
                run.by_time += !box_go;
#ifndef OLD
                if (other) dialog_other = 0;  /* once: L3 + R3 is the menu's again */
#endif
                if (gone_on_key && message_box.thread[0]) {
                    char gone[128];
                    snprintf(gone, sizeof(gone), "%s:trace:dialog:MSGBOX_DlgProc Message number 0x0082 is being ignored.",
                             message_box.thread);
                    (void)pw_message_box_line(&message_box, gone, now);
                }
            }
            box_go = 0;
            run.open_at_end = box_open;
        }
        /* the pad: L3 + R3 while a question is open */
        if (press_ms && now >= press_ms && !pressed_once && box_open) box_go = pressed_once = 1;
        { /* the kit's dialog check, then 0021's */
            const int dialog = up_ms && now >= up_ms && (!gone_ms || now < gone_ms);

            if (dialog != dialog_seen) {
                dialog_seen = dialog;
#ifndef OLD
                dialog_since = dialog ? now : 0;
                if (!dialog) dialog_other = 0;
#endif
            }
#ifndef OLD
            if (pw_game_dialog_due(&game_dialog, &message_box, dialog_since, now, &dialog_told)) {
                char notice[600];

                pw_game_dialog_notice(&game_dialog, keys, notice, sizeof(notice));
                dialog_other = 1;
                if (!run.notices++) snprintf(run.first, sizeof(run.first), "%s", notice);
            }
#else
            (void)keys;
#endif
        }
    }
    return run;
}

int main(void)
{
    Run run;

    /* 721: the folder picker the headset never showed */
    run = simulate(folder_721, 1100, 0, 0, 0, 1, 120000);
    puts(run.first);
    CHECK("721: the player is told about the folder picker", run.notices == 1);
    CHECK("721: the notice names it and says it wants a folder", strstr(run.first, "Browse for Folder") && strstr(run.first, "wants a folder"));
    CHECK("721: the notice says where a folder can go", strstr(run.first, "Launch arguments"));
    CHECK("721: the notice says Circle closes it (the kit's dialog keys)", strstr(run.first, "Circle or L3 + R3"));
    CHECK("721: nothing is pressed by time, the player picks", run.keys == 0);
    /* 721 with the player's L3 + R3: Escape, once */
    run = simulate(folder_721, 1100, 0, 0, 60000, 1, 120000);
    CHECK("721: L3 + R3 closes it with Escape", run.keys == 1 && run.escapes == 1 && run.by_time == 0);
    CHECK("721: after its one answer L3 + R3 is the menu's again, though the window stays", run.open_at_end == 0);
    run = simulate(folder_721, 1100, 0, 0, 0, 1, 120000);
    CHECK("721: unanswered, L3 + R3 answers the window", run.open_at_end == 1);
    run = simulate(folder_721, 1100, 30000, 0, 0, 1, 120000);
    CHECK("721: once the window is gone L3 + R3 is the menu's", run.open_at_end == 0 && run.notices == 1);
    /* no dialog keys (a controller preset): only L3 + R3 is offered */
    run = simulate(folder_721, 1100, 0, 0, 0, 0, 5000);
    CHECK("721 without dialog keys: L3 + R3 only", strstr(run.first, "(L3 + R3 closes the window.)") && !strstr(run.first, "Circle"));
    /* told at the grace, not before: a message box's text may still come */
    run = simulate(folder_721, 1100, 0, 0, 0, 1, 1100 + 1400);
    CHECK("721: not told before the grace", run.notices == 0);
    run = simulate(folder_721, 1100, 0, 0, 0, 1, 1100 + 1600);
    CHECK("721: told once the grace is over", run.notices == 1);

    /* 722: the message box is 0013's, and only 0013's: its text, Enter after 20 s, no second notice */
    run = simulate(box_722, 1010, 21100, 1, 0, 1, 60000);
    puts(run.first);
    CHECK("722: the message box's text is the notice", run.notices == 1 && strstr(run.first, "The game says: No optimal timer widgets"));
    CHECK("722: time answers it with Enter", run.keys == 1 && run.enters == 1 && run.by_time == 1);
    /* the kit's check still up a moment after the box's end line: no window notice for what was a box */
    run = simulate(box_722, 1010, 26000, 1, 0, 1, 60000);
    CHECK("722: a box whose window lingers isn't told twice", run.notices == 1);

    /* another kind of window: a launcher's own dialog */
    {
        static const Line setup[] = {
            { 500, "0030:trace:dialog:DIALOG_ParseTemplate32 DIALOGEX 0, 0, 309, 176, 0" },
            { 500, "0030:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"Game \\\"Setup\\\"\"" },
            { 501, "0030:trace:dialog:DIALOG_GetControl32     L\"Button\" #0001 1, 198, 155, 50, 14, 50010001, 00000000, 00000000" },
            { 0, NULL },
        };
        run = simulate(setup, 600, 0, 0, 0, 1, 5000);
        puts(run.first);
        CHECK("a launcher's dialog is told with its caption", run.notices == 1 && strstr(run.first, "can't show: Game \"Setup\". (Cross presses"));
    }
    /* a window the kit sees with no template Wine traced */
    run = simulate((const Line[]){ { 0, NULL } }, 600, 0, 0, 0, 0, 5000);
    CHECK("a window without a template is told too", run.notices == 1 && strstr(run.first, "a window the headset can't show. (L3 + R3"));

    /* 727: the window's field text is in the notice (before 0022 it said only "Dialog.") */
    run = simulate(robocop_727, 2028, 0, 0, 0, 1, 10000);
    puts(run.first);
    CHECK("727: the player is told, once, and nothing is pressed by time", run.notices == 1 && run.keys == 0);
    CHECK("727: the notice has the caption and what the field says",
          strstr(run.first, "can't show, Dialog: Stand-in: what the game puts in the field. A second line, \"quoted\". (Cross"));

#if !defined(OLD) && !defined(BEFORE_0022)
    /* 727's lines through the parser: whose resource, what it says, and which lines the log keeps */
    {
        static PwGameDialog d;
        static PwGameModules m;
        int kept = 0, left = 0;

        memset(&d, 0, sizeof(d));
        memset(&m, 0, sizeof(m));
        for (const Line *l = robocop_727; l->line; l++) {
            const int r = pw_game_dialog_line(&d, l->line);

            pw_game_modules_line(&m, l->line);
            kept += r >= 0;
            left += r < 0;
        }
        printf("727: the log keeps %d of its lines, leaves out %d\n", kept, left);
        CHECK("727: the dialog resource looked up just before it", !strcmp(d.resource, "#0065") && d.module == 0x140000000ull);
        CHECK("727: and the module holding it, by the end of its path",
              !strcmp(pw_game_modules_name(&m, d.module), "...steam-1681430\\Game\\Binaries\\Win64\\RoboCop-Win64-Shipping.exe"));
        CHECK("727: a path that fits is whole", !strcmp(pw_game_modules_name(&m, 0x8DFC1D0000ull), "") ||
              strstr(pw_game_modules_name(&m, 0x8DFC1D0000ull), "comctl32.dll"));
        CHECK("727: no name for an address nothing loaded at", !pw_game_modules_name(&m, 0x150000000ull)[0] &&
              !pw_game_modules_name(&m, 0)[0]);
        CHECK("727: it has a field, not a password one", d.edit && !d.secret);
        CHECK("727: the log leaves out the manifest lookup, the resource walk and the field's messages, keeps the rest",
              left == 4 && kept == 14);
    }
    /* a password field's text is never kept, not in the notice and not in the log */
    {
        static const Line login[] = {
            { 500, "0030:trace:dialog:DIALOG_ParseTemplate32 DIALOGEX 0, 0, 200, 90, 0" },
            { 500, "0030:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"Sign in\"" },
            { 500, "0030:trace:dialog:DIALOG_GetControl32     L\"Static\" L\"Password:\" 1001, 5, 5, 50, 10, 50020000, 00000000, 00000000" },
            { 500, "0030:trace:dialog:DIALOG_GetControl32     L\"Edit\" L\"\" 1002, 60, 5, 100, 12, 50810020, 00000000, 00000000" },
            { 501, "0030:trace:edit:EDIT_WM_SetText L\"hunter2\"" },
            { 0, NULL },
        };
        static PwGameDialog d;
        int kept = 0;

        memset(&d, 0, sizeof(d));
        for (const Line *l = login; l->line; l++) kept += pw_game_dialog_line(&d, l->line) >= 0;
        CHECK("a password field: its text isn't kept, the label is", d.secret && !strcmp(d.text, "Password:"));
        CHECK("a password field: its text line isn't in the log", kept == 4);
        run = simulate(login, 600, 0, 0, 0, 1, 5000);
        CHECK("a password field: the notice has the label only", strstr(run.first, "Sign in: Password: (") && !strstr(run.first, "hunter2"));
    }
    /* a field's text on another thread, or past the few a dialog gets, isn't the dialog's and isn't logged */
    {
        static PwGameDialog d;

        memset(&d, 0, sizeof(d));
        (void)pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOG 0, 0, 100, 50, 0");
        assert(pw_game_dialog_line(&d, "0024:trace:edit:EDIT_WM_SetText L\"no field yet\"") == -1 && !d.text[0]);
        (void)pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_GetControl32     L\"EDIT\" L\"start\" 7, 1, 1, 9, 9, 50010000, 0, 0");
        assert(d.edit && !strcmp(d.text, "start"));
        assert(pw_game_dialog_line(&d, "0040:trace:edit:EDIT_WM_SetText L\"other thread\"") == -1);
        for (int i = 0; i < PW_GAME_DIALOG_FIELD_LINES; i++) assert(pw_game_dialog_line(&d, "0024:trace:edit:EDIT_WM_SetText L\"x\"") == 0);
        assert(pw_game_dialog_line(&d, "0024:trace:edit:EDIT_WM_SetText L\"one too many\"") == -1);
        assert(!strcmp(d.text, "start x x x x"));
        /* a template made in memory: no lookup before it on its thread, so none is named */
        (void)pw_game_dialog_line(&d, "0040:trace:resource:LdrFindResource_U module 0000000180000000 type #0005 name L\"ABOUT\" lang 0000 level 3");
        (void)pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOG 0, 0, 100, 50, 0");
        assert(!d.resource[0] && !d.module && !d.text[0] && d.fields == 0);
        /* the other thread's own template does get it, by name */
        (void)pw_game_dialog_line(&d, "0040:trace:dialog:DIALOG_ParseTemplate32 DIALOG 0, 0, 100, 50, 0");
        assert(!strcmp(d.resource, "ABOUT") && d.module == 0x180000000ull);
        /* a long text stays in its buffer, cut at a whole character, and the notice in its */
        {
            char longest[1024] = "0040:trace:dialog:DIALOG_GetControl32     L\"Static\" L\"";
            size_t n = strlen(longest);
            char notice[600];

            while (n + 12 < sizeof(longest)) { memcpy(longest + n, "\\4f60", 5); n += 5; }
            memcpy(longest + n, "\" 1, 1, 1", 9);
            longest[n + 9] = 0;
            (void)pw_game_dialog_line(&d, longest);
            (void)pw_game_dialog_line(&d, longest);
            assert(strlen(d.text) < sizeof(d.text) && strstr(d.text, "...") && !strstr(d.text, "\xe4\xbd..."));
            for (size_t size = 1; size < sizeof(notice); size++) {
                pw_game_dialog_notice(&d, 1, notice, size);
                assert(strlen(notice) < size);
            }
        }
    }
    /* the modules: one loaded again at an address takes its place; a full list keeps what it has */
    {
        static PwGameModules m;

        memset(&m, 0, sizeof(m));
        pw_game_modules_line(&m, "0024:trace:loaddll:build_module Loaded L\"C:\\\\a.dll\" at 0000000180000000: builtin");
        pw_game_modules_line(&m, "0024:trace:loaddll:build_module Loaded L\"C:\\\\b.dll\" at 0000000180000000: native");
        assert(m.count == 1 && !strcmp(pw_game_modules_name(&m, 0x180000000ull), "C:\\b.dll"));
        for (unsigned i = 0; i < PW_GAME_DIALOG_MODULES + 4; i++) {
            char line[160];

            snprintf(line, sizeof(line), "0024:trace:loaddll:build_module Loaded L\"C:\\\\m%u.dll\" at %016X: builtin", i, 0x1000000u + i);
            pw_game_modules_line(&m, line);
        }
        assert(m.count == PW_GAME_DIALOG_MODULES && !strcmp(pw_game_modules_name(&m, 0x180000000ull), "C:\\b.dll"));
        pw_game_modules_line(&m, "0024:trace:loaddll:build_module Loaded L\"C:\\\\broken.dll");
        pw_game_modules_line(&m, "0024:warn:module:load_dll Loaded L\"x\" at 0000000190000000: builtin");
    }
#endif

#ifndef OLD
    /* the parser on its own */
    {
        PwGameDialog d = {0};
        char notice[600];

        assert(pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_ParseTemplate32 DIALOG 15, 40, 216, 195, 0") == 1 && d.serial == 1);
        /* another thread's lines don't change it */
        assert(pw_game_dialog_line(&d, "0040:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"Other\"") == 0 && !d.caption[0]);
        assert(pw_game_dialog_line(&d, "0040:trace:dialog:DIALOG_GetControl32     L\"SysTreeView32\" L\"\" 14145, 5") == 0 && !d.folder);
        assert(pw_game_dialog_line(&d, "0040:trace:msgbox:MSGBOX_OnInit L\"x\"") == 0 && !d.message);
        /* a tree of the game's own isn't Wine's folder picker; a window name with quotes and a resource number */
        (void)pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_GetControl32     L\"SysTreeView32\" L\"a \\\"b\\\" \\\\\" 1001, 5");
        assert(!d.folder);
        (void)pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_GetControl32     L\"SysTreeView32\" #0002 14145, 5");
        assert(d.folder);
        /* a long caption stays in its buffer, and the notice in its */
        {
            char longest[1024] = "0024:trace:dialog:DIALOG_ParseTemplate32  CAPTION L\"";
            size_t n = strlen(longest);

            while (n + 6 < sizeof(longest)) { memcpy(longest + n, "\\4f60", 5); n += 5; }
            longest[n] = 0;
            assert(pw_game_dialog_line(&d, longest) == 0 && strlen(d.caption) < sizeof(d.caption) && d.caption[0]);
            for (size_t size = 1; size < sizeof(notice); size++) {
                pw_game_dialog_notice(&d, 1, notice, size);
                assert(strlen(notice) < size);
            }
        }
        /* what isn't one */
        assert(pw_game_dialog_line(&d, "") == 0 && pw_game_dialog_line(&d, ":trace:dialog:DIALOG_ParseTemplate32 DIALOG 1") == 0);
        assert(pw_game_dialog_line(&d, "a thread id that is far too long:trace:dialog:DIALOG_ParseTemplate32 DIALOG 1") == 0);
        assert(pw_game_dialog_line(&d, "0024:fixme:dialog:DIALOG_ParseTemplate32 DIALOG 1") == 0 && d.serial == 1);
        assert(pw_game_dialog_line(&d, "0024:trace:dialog:DIALOG_GetControl32     L\"SysTreeView32\" L\"\"") == 0);
    }
#endif
    printf("game dialogs: %d of %d checks pass%s\n", checks - failed, checks, failed ? "" : ": ok");
    return failed ? 1 : 0;
}
