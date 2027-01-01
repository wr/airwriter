// SPDX-License-Identifier: GPL-3.0-or-later
//
// The board's printer list (W-1088): printers_core's records kept in NVS
// (namespace "printers", key "list"), fed what the port says, and each shared
// record put on AirPrint (the oldest port record at ipp_server printer 0, the
// rest at 1..; W-1116). A board set up before W-1088 gets its records from what
// it had, once; the old keys stay where they were.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "printers_core.h"
#include "ipp_server.h"
#include "lt_node.h"

typedef enum {
    PORT_NONE,              // nothing found on the port yet
    PORT_IMAGEWRITER,       // ImageWriter commands may go to J2
    PORT_UNKNOWN_FOUND,     // something that never answered ESC ?: asked again at line-up
    PORT_UNKNOWN_SAID,      // the person said "Something else": nothing is sent to it
    PORT_STYLEWRITER,       // W-1103: a StyleWriter's own bytes (57600, no flow control) go to J2
    PORT_QDLASER,           // W-1102: a QuickDraw LaserWriter's packets, at its own clock, go to J2
} port_mode_t;

typedef struct {
    uint8_t  mac[6];
    uint16_t epoch;                  // CONFIG_AIRWRITER_LASER_UUID_EPOCH: W-1082's uuids hold
    // Set up before W-1088 (Wi-Fi saved, no list stored): its records are
    // made from `legacy`, whose ImageWriter fields the caller fills; the
    // LaserWriter's and the port's old uuid are read here.
    int         updated_board;
    pr_legacy_t legacy;
    // A port record's jobs. W-1116: its ctx is set per record to (slot << 8 | record id),
    // as at_sink's, so the job's end goes to the record's slot (ipp_server_job_done_for).
    ipp_doc_sink_t port_sink;
    // An AppleTalk LaserWriter's jobs: its ctx is set per printer to
    // (slot << 8 | record id), for laser_job_begin and ipp_server_job_done_for.
    ipp_doc_sink_t at_sink;
    // The port's own state now: the printer on the port's (pr_port_live_id; every other
    // port record is offline, W-1116). W-1179: socket `sock`'s (0 port 1, 1 port 2); all zero for
    // a socket doing LocalTalk. No list lock is taken in it.
    void (*port_live)(int sock, pr_live_t *out);
    // The port record whose job is at socket `sock` now, or whose failure still shows there;
    // 0 for none, or for a job that is the socket's own printer's (a Mac's ImageWriter job).
    // The socket's state is that record's meanwhile (pr_port_live_job). Optional. No list lock
    // is taken in it.
    int  (*port_job)(int sock);
    void (*port_screen)(const char *dither, int gain);  // its halftone was changed
    void (*look)(void);              // "Look for printers": ask the port again
    void (*changed)(void);           // names, sharing or the port's kind changed
    // W-1116: a record was put on AirPrint, moved or taken off (printers_apply), after the
    // job that held its slot if there was one: a slot starts with no state, so what each
    // port slot says is pushed again (main's port_push). Optional. No list lock held.
    void (*placed)(void);
    // W-1103, both optional, both after the post is stored and applied and with
    // no list lock held. clean: one cleaning of printer `id`'s print head
    // (0, or an HTTP status, printers_post's: 409 with the page's sentence in err when the
    // printer can't be had now, 409 with none when another printer is on the port).
    // confirm_sw: the person named the port's printer a
    // StyleWriter; ask it with the full sequence and record the model it gives
    // (printers_port_set_sw_model), or keep the pick, offline, if it is silent.
    int  (*clean)(int id, char *err, size_t cap);
    void (*confirm_sw)(int id);
    // W-1116, optional, after the post is stored and applied, no list lock held: the person
    // set port record `id`'s model (pr_post_t.model_id, any family) or removed it (R19; `id`
    // is gone by then); the port's last answer is forgotten for the record on the port, so
    // the board asks the port again at once.
    void (*port_model)(int id);
    // W-1179: how many printer sockets the board has: 2 on rev 2026.11, else 1 (or 0); and
    // whether its case names its sockets port 1 and port 2 (rev 2026.11, the LC included).
    int  n_ports, port_names;
} printers_cfg_t;

// Whether a list is stored and reads back: before printers_start, to tell a
// board set up before W-1088 from one already on it.
int         printers_stored(void);
// Before ipp_server_start: loads (or makes) the list.
esp_err_t   printers_start(const printers_cfg_t *cfg);

// W-1179: every printers_port_* below that takes `k` is about socket k (0 port 1, 1 port 2); a
// board with one printer socket passes 0. Answers on one socket never move the other's printer,
// but may move its record: a printer moved from the other socket keeps its record
// (printers_core.h, pr_port_seen).
//
// What the port said when asked: the self-ID's model (iw_model_t) with the
// line ready, or not ready. Returns the core's result (pr_port_seen): the record id the
// answer belongs to, PR_SEEN_AGAIN for the first of the two answers that change the list
// (R16: a new model, or one that replaces Something else or drops an Unknown record), or -1.
int         printers_port_seen(int k, int iw_model, int ready);
// W-1103: a StyleWriter answered on the port as `m` (SW_NONE: nothing did, no
// change). Its record's at once where nothing else would change; else (a record
// of its own to make, a Something else record to replace, an Unknown record to
// drop: R16) once it has answered twice (pr_port_seen_sw, W-1116). Returns the
// core's result (the record id, PR_SEEN_AGAIN for the first of those two, or -1).
int         printers_port_seen_sw(int k, sw_model_t m);
// What laser.c heard (once per printer, its link as at_link_t) and its query:
// answered on at_link at net.node with its page count (-1 none), or not
// (at_link -1). W-1098: a printer the list has under an old name keeps its
// record (pr_at_answered).
// W-1186: twin: the same name still answers on the other cable, so this is a second printer.
void        printers_at_seen(int at_link, const uint8_t *name, const uint8_t *type, int twin);
void        printers_at_queried(int id, int ok, const lw_info_t *info, int at_link, uint16_t net,
                                uint8_t node, int32_t pages);

// What old Macs are offered on a link (at_link_t): on a way in that is on,
// every printer AirWriter can carry there (pr_offers): the port's ImageWriter
// as the node's own name, AppleTalk printers from other links under their own,
// and (W-1193) the port's StyleWriters for the link's adapter (o->swa,
// pr_offers_swa); on one that is off, nothing. The AirWriter marker (host)
// either way.
void        printers_offers(int at_link, int on, const char *host, lt_offers_t *o);

// W-1193: port record `id` is one a Mac on `at_link` is offered through the StyleWriter
// adapter right now (pr_offers_swa): asked again as a Mac's request to print arrives, under
// the job lock, since the offers a link holds are only as new as the list's last change.
int         printers_swa_offered(int at_link, int id);
// W-1301: the same for a QuickDraw LaserWriter and Apple's LaserWriter 300 driver.
int         printers_lws_offered(int at_link, int id);
// W-1193: a Mac renamed port StyleWriter `id` through the adapter: the rename the page makes
// (pr_rename: its AirPrint name and its name on every link), stored and applied. -1 for any
// other record. Writes flash: never from a link's task.
int         printers_rename(int id, const char *name);

// Who gets the test page (the button, the page): the port's ImageWriter
// or StyleWriter, else the first shared printer. Its id, *port 1 for the port's; -1 for none.
int         printers_test_target(int *port);
// What printer id's test page is: the port's ImageWriter's, an identified
// LaserWriter's, the port's StyleWriter's (W-1103) or QuickDraw LaserWriter's
// (W-1102), an AppleTalk ImageWriter's (W-1090: the ImageWriter's page over
// PAP), or none (no such printer, or one with no page). 0 to 3 are the
// numbers this answered before W-1102.
typedef enum { PR_TEST_NONE, PR_TEST_IMAGEWRITER, PR_TEST_LASER, PR_TEST_STYLEWRITER,
               PR_TEST_QDLASER, PR_TEST_AT_IMAGEWRITER } pr_test_kind_t;
pr_test_kind_t printers_test_kind(int id);
// A printer's name, and a LaserWriter's product and PostScript version ("" for
// none): -1 with no such printer. An AppleTalk ImageWriter's product is "ImageWriter
// II", the model statistics count it as, and its version "".
int         printers_describe(int id, char *name, size_t ncap, char *product, size_t pcap,
                              char *version, size_t vcap);

port_mode_t printers_port_mode(int k);
int         printers_port_is_imagewriter(int k);
int         printers_port_is_stylewriter(int k);
// A printer of a port family (an ImageWriter, a StyleWriter, a QuickDraw LaserWriter) on the
// port, shared over AirPrint: the panel
// follows its state.
int         printers_port_shared(int k);
// The port ImageWriter's model; PR_MODEL_NONE for anything else.
pr_model_t  printers_port_model(int k);
// The record of the printer on socket k, 0 for none.
int         printers_port_record(int k);
// The port StyleWriter's model; SW_NONE for anything else.
sw_model_t  printers_port_sw_model(int k);
// W-1102: a QuickDraw LaserWriter answered 83 3E on the port (pr_port_seen_qd: the record id,
// PR_SEEN_AGAIN, or -1); the clock on HSKi stopped (pr_port_clock_gone); the port's QuickDraw
// LaserWriter's model, QD_NONE for anything else.
int         printers_port_seen_qd(int k, uint8_t engine);
void        printers_port_clock_gone(int k);
// Socket k has a device on it that answers nothing, or no longer (pr_port_unrecognized).
void        printers_port_unrecognized(int k, int on);
// The model the person picked for socket k's printer, which gave a reply AirWriter doesn't
// know (pr_port_picked).
pr_model_t  printers_port_picked(int k, pr_model_t want);
qd_model_t  printers_port_qd_model(int k);
// W-1116: what the port's records hold, for port_policy's order of questions, read in one
// pass: any StyleWriter record (sw), an original ImageWriter record (iw1), an original
// StyleWriter record (sw1). Each out may be NULL.
void        printers_port_listed(int *sw, int *iw1, int *sw1);
// W-1103: who answered on the port last (pr_heard_t: the list's history, which the port task
// and a pending sighting read; a job's gate and the StyleWriter glue read what is on the port
// now and the job's own answers instead, W-1116), and an answer of the record's own printer
// that names no model (a StyleWriter's `1` and `2`, a job that printed, the full sequence once
// the record has its model; PR_HEARD_NONE changes nothing). Not stored. Any task, the printer
// task included: nothing here writes flash.
int         printers_port_heard(int k);
void        printers_port_answered(int k, int heard);
// W-1116: a job, test page or cleaning is for port record `id`, but another port record's
// printer is the one on the port (pr_port_absent): the job is answered busy and the test page
// and cleaning 409, so one record's work never goes to another's printer. 0 for the one on the
// port, a quiet port, or an AppleTalk printer. Reads the live state as printers_json does.
int         printers_port_absent(int id);
// W-1116: an ImageWriter is the printer on the port now: the current record is one and it is
// present (pr_port_on), not the list's last answer. The StyleWriter glue's `swapped`. Reads the
// live state as printers_json does.
int         printers_port_on_is_imagewriter(int k);
// W-1102: port record `id`'s family (doc_begin reads the job's own family from its record, not
// the port's, W-1116). PR_FAM_NONE for an AppleTalk printer or no such record.
pr_family_t printers_record_family(int id);
// W-1102: the family of the printer on the port (pr_port_current); PR_FAM_NONE for none,
// "Unknown printer" or "Something else".
pr_family_t printers_port_family(int k);
// W-1116: port record `id`'s model (pr_model_t), PR_MODEL_NONE for no such port record, and its
// halftone and gain (-1 for no such port record). A job or test page reads its own record's,
// not the printer on the port's.
pr_model_t  printers_record_model(int id);
// W-1179: the socket port record `id` was last seen on (0 for any other id, or a board with one),
// which a job, test page or cleaning for it selects; and the socket LocalTalk is on, 1 or 2 (0
// none), which /api/printers gives the printers heard there.
int         printers_record_sock(int id);
void        printers_set_lt_port(int port);
// W-1193: every socket doing LocalTalk, bit k for socket k (rev 2026.11 may have both): a port
// StyleWriter whose socket is one is offered to no Mac (pr_offers_swa). Wherever
// printers_set_lt_port is called.
void        printers_set_lt_socks(unsigned mask);
int         printers_record_screen(int id, char *dither, size_t cap, int *gain);
// Port record `id`'s Darkness (pr_dark): 1 Dark, 0 Normal, another kind of printer or no such
// port record.
int         printers_record_dark(int id);
// W-1116: what an ImageWriter job (or test page) on port record `id` does after its own ESC ?
// and plain questions (pr_job_gate), given only what they got -- `heard` (pr_heard_t) and the
// model it named, never the list's history -- and whether the line is up now: PR_GATE_GO to
// send its page, PR_GATE_OTHER to abort (another model or a StyleWriter answered), PR_GATE_WAIT
// to keep waiting with nothing sent.
pr_gate_t   printers_job_gate(int id, int heard, pr_model_t heard_model, int line_up);
// The full sequence found the port's StyleWriter to be `m`: the record the person picked
// (W-1116, `id`) takes it (no notice: the person had named it a StyleWriter already; sharing
// stays as it was), and `m` is the printer on the port now. No-op for an `id` that is not a
// StyleWriter port record.
void        printers_port_set_sw_model(int k, int id, sw_model_t m);
// The printer on the port's name (pr_port_current), "" with none: the test page's.
void        printers_port_name(int k, char *out, size_t cap);
// W-1116: the name vintage Macs see for the printer port and the queue name at boot
// (pr_chooser_name): the oldest ImageWriter record's, fixed across swaps, else the oldest
// port record's, else "AirWriter".
void        printers_chooser_name(char *out, size_t cap);
// W-1116: a record's AirPrint slot as last put there (0 the oldest port record's), -1 none.
int         printers_slot_of(int id);
// W-1116: the port records on AirPrint, in list order, for what each one's printer is told
// (main's port_push): its slot, kind and model and what it says of itself (pr_port_say_t).
// The live state is read as printers_json reads it. How many; a record without a slot is
// left out.
// W-1179: sock is the socket the record was last seen on, whose state is its own (say OWN).
typedef struct { uint8_t slot, sock, id, kind, model, say; } printers_port_slot_t;
int         printers_port_slots(printers_port_slot_t out[], int max);
// Socket k's printer's halftone and gain, from its record: -1 with no port printer.
int         printers_port_screen(int k, char *dither, size_t cap, int *gain);
// The page's old Printer pane changed the screen: port 1's record follows.
void        printers_port_set_screen(const char *dither, int gain);

// Printer 0 as its record says (the oldest port record, at ipp/print and its own ipp/p<id>),
// for ipp_server_start; NULL when it is not shared or not an ImageWriter or a StyleWriter.
// Counts as applied.
const ipp_printer_cfg_t *printers_port_ipp(void);
// Puts each shared printer on AirPrint as its record now says, where that
// changed since it was last put there (every other shared record, port or
// AppleTalk, in the lowest free slot of 1.., kept for its life there), and
// gives laser.c the AppleTalk printers. A change that met a job in its slot
// waits: the job's end calls this again. After laser_start.
void        printers_apply(void);

// GET /api/printers and POST /api/printers (pr_post's actions): 0, or an
// HTTP status with a sentence for the page in err.
void        printers_json(char *buf, size_t cap);
int         printers_post(const char *body, char *err, size_t cap);
// The "printers" member of /api/status: {"count":N,"shared":M,"port":"..."} (W-1179: and
// "port2" with two printer sockets).
void        printers_status_json(char *buf, size_t cap);
