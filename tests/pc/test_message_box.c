/* The shell's message boxes (pc/vrtitle/patches/0013, native/pw_message_box.h): the lines are Wine 11's own, from
 * players' reports and from a program that opened each kind of box and was answered by the same keys. */
#include "pw_message_box.h"
#include <assert.h>

static PwMessageBox box;
static int line(const char *text, uint64_t ms) { return pw_message_box_line(&box, text, ms); }
#define OPEN(id, text) id ":trace:msgbox:MSGBOX_OnInit L\"" text "\""
#define GONE(id) id ":trace:dialog:MSGBOX_DlgProc Message number 0x0082 is being ignored."

int main(void)
{
    char notice[600];

    /* The Talos Principle VR 651, Serious Sam VR 570: Escape goes on, OK would open a web page and leave */
    assert(line(OPEN("0024", "Display driver is too old or version cannot be determined.\\nPress OK to update driver, or Cancel to continue."), 1000) == 1);
    assert(!strcmp(box.text, "Display driver is too old or version cannot be determined. Press OK to update driver, or Cancel to continue."));
    assert(line("0024:trace:dialog:MSGBOX_DlgProc Message number 0x000f is being ignored.", 1001) == 0);
    pw_message_box_notice(&box, notice, sizeof(notice));
    puts(notice);
    assert(pw_message_box_key(&box, 900, 0) == 0); /* the loop's clock a little behind the line's */
    assert(pw_message_box_key(&box, 20999, 0) == 0);
    assert(pw_message_box_key(&box, 21000, 0) == PW_MESSAGE_BOX_ESCAPE);
    assert(pw_message_box_key(&box, 21016, 0) == 0);
    assert(line("0124:trace:dialog:MSGBOX_DlgProc Message number 0x0082 is being ignored.", 21020) == 0); /* another's */
    assert(line(GONE("0024"), 21020) == 2);
    assert(pw_message_box_key(&box, 90000, 0) == 0 && pw_message_box_key(&box, 90000, 1) == 0);
    /* Pirates VR 602: one button; the player answers before the time is up */
    assert(line(OPEN("0024", "Windows Mixed Reality is not supported on this Windows version. \\nNote: UE4 only supports Windows Mixed Reality on Windows 10 Release 1809 or higher. Current version: Windows 10"), 5000) == 1);
    assert(!strstr(box.text, "  ") && box.serial == 2);
    assert(pw_message_box_key(&box, 6000, 1) == PW_MESSAGE_BOX_ENTER);
    assert(line(GONE("0024"), 6001) == 2);
    /* a box that takes neither key: each twice, then left alone; the player still can */
    assert(line(OPEN("0040", "Fatal error!\\r\\n\\r\\n"), 100) == 1 && !strcmp(box.text, "Fatal error!"));
    assert(pw_message_box_key(&box, 20100, 0) == PW_MESSAGE_BOX_ENTER);
    assert(pw_message_box_key(&box, 25099, 0) == 0 && pw_message_box_key(&box, 25100, 0) == PW_MESSAGE_BOX_ESCAPE);
    assert(pw_message_box_key(&box, 30100, 0) == PW_MESSAGE_BOX_ENTER && pw_message_box_key(&box, 35100, 0) == PW_MESSAGE_BOX_ESCAPE);
    assert(pw_message_box_key(&box, 95100, 0) == 0 && pw_message_box_key(&box, 95200, 1) == PW_MESSAGE_BOX_ENTER);
    /* a question about losing something waits for the player */
    assert(line(OPEN("0024", "Delete this save?"), 100) == 1 && pw_message_box_key(&box, 900000, 0) == 0);
    pw_message_box_notice(&box, notice, sizeof(notice));
    assert(strstr(notice, "L3 + R3 answers it") && !strstr(notice, "20 seconds"));
    assert(pw_message_box_key(&box, 900001, 1) == PW_MESSAGE_BOX_ENTER);
    assert(line(OPEN("0024", "The old cache was deleted."), 100) == 1 && pw_message_box_key(&box, 20100, 0) == PW_MESSAGE_BOX_ENTER);
    /* quotes, backslashes, letters of other languages, a pair, as Wine writes them */
    assert(line(OPEN("0024", "One \\\"quoted\\\" line.\\nNext\\tline \\00e9 \\4f60\\597d \\d83d\\de00 \\\\ end"), 1) == 1);
    assert(!strcmp(box.text, "One \"quoted\" line. Next line \xc3\xa9 \xe4\xbd\xa0\xe5\xa5\xbd \xf0\x9f\x98\x80 \\ end"));
    /* cut texts and broken lines stay inside the buffers */
    assert(line("0024:trace:msgbox:MSGBOX_OnInit L\"cut \\00", 1) == 1 && line("0024:trace:msgbox:MSGBOX_OnInit L\"cut \\", 1) == 1);
    {
        char longest[1024] = "0024:trace:msgbox:MSGBOX_OnInit L\"";
        size_t n = strlen(longest);

        while (n + 6 < sizeof(longest)) { memcpy(longest + n, "\\4f60", 5); n += 5; }
        longest[n] = 0;
        assert(line(longest, 1) == 1 && strlen(box.text) < sizeof(box.text));
        for (size_t size = 130; size < sizeof(notice); size++) {
            pw_message_box_notice(&box, notice, size);
            assert(strlen(notice) < size && strstr(notice, "answers it") == NULL && strstr(notice, "20 seconds.)"));
        }
    }
    /* what isn't a box */
    assert(line("", 1) == 0 && line("0024:fixme:msgbox:other", 1) == 0 && line("Display: L\"x\"", 1) == 0 && line(":trace:msgbox:MSGBOX_OnInit L\"x\"", 1) == 0);
    assert(line("a thread id that is far too long:trace:msgbox:MSGBOX_OnInit L\"x\"", 1) == 0);
    puts("message boxes: ok");
    return 0;
}
