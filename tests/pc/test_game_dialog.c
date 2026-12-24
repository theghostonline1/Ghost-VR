/* The title's other dialogs (pc/vrtitle/patches/0021, native/pw_game_dialog.h): a window the game waits on that isn't
 * a message box. The lines are Wine's own trace from players' reports, run through the title loop's steps as
 * wine64_main.c takes them each tick (0013's message box first, then the kit's dialog check and 0021's notice), with
 * the kit's dialog check coming up when the report's "PW_WINE64 dialog box up" did.
 *   cc ... -DOLD: the title before 0021 (only the message boxes), so the checks the change is for fail */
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
