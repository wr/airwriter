# Voice and tone

How AirWriter writes, wherever a person reads it: the settings page, the wiki, the README, the
shop and forum posts. Read this before writing any of them.

## Readers

People with a vintage Apple printer, and sometimes a vintage Mac. A few know LocalTalk from
EtherTalk. Most just want the ImageWriter from the swap meet to print a photo from their phone.
Write for them. The rest goes in the engineering docs.

## Four voices

| Where | Voice |
|---|---|
| Settings page, setup, notices, status names | Product |
| Wiki | Docs |
| README, shop, forums, Hackaday | Wells |
| AGENTS.md, specs, plans, commits, Linear | Engineering |

**Product.** As short as it can be. Labels over sentences, and one line of help at most.

- Buttons: Title Case, starting with a verb. An ellipsis when the button opens a sheet or asks
  for more (**Add a Printer…**, **Remove Printer…**). None when it acts at once (**Print Test
  Page**, **Check Now**).
- Notices only for something that needs a decision. A title that names the problem, one line
  on what to do, and buttons for the choice: "Unrecognized printer on the printer port" / "If
  it's an ImageWriter, choose its model." / **Choose Model…** **Dismiss**.
- Status names stay the same on the page, the phone and the wiki: Ready, Printing, Needs
  attention, Offline, The last job failed. Cleaning, a StyleWriter cleaning its print head, is
  the page's and the wiki's only.
- Status lines are the phone's words exactly, then after the colon one thing to check. No second
  step, no reason, and no variant for one model or situation: steps and reasons go in the
  wiki's troubleshooting row for that status.
- A new screen or dialog gets a title, labels and buttons. Add a help line only if it can't be
  used without one. No confirmation line after an action and no edge-case foot text the wiki can
  carry. Error lines only when something went wrong.

**Docs.** What the reader does and what they see. Numbered steps for procedures, tables for
lookups, problem then fix in troubleshooting. Anything on screen goes in bold, spelled exactly as
it appears. Addresses, file names and commands go in code. A page starts with its first paragraph:
GitHub shows the page's name as its title, so a `#` heading repeating it shows twice.

**Wells.** First person and casual, like the shop and the TinkerDifferent thread. Mixed sentence
lengths, the odd "(me!)" or ":)", and a request for testers. Few headings and no bold lead-ins.
Only the technical details you'd tell a friend.

**Engineering.** Precise and complete. Internals, timings, test status and known issues all
belong here, and only here. Name Linear issues by ID and title. AGENTS.md is instructions
only. A commit message gives the reason for the change.

## Principles

These apply to the product, docs and Wells voices.

1. **The reader's side.** Describe what people do and see, not what AirWriter does inside.
   "Connect the printer and switch it on. It shows up in **Printers**." Not "AirWriter
   identifies the printer on its port at startup."
2. **Objects don't think or talk.** AirWriter, the page and the printer don't speak, ask, tell,
   say, report, hold, decide, know, find or search.
3. **Cut what the reader can't use.** Mechanics, timings, internal names, edge cases, and scope
   negatives the reader didn't ask about ("Portable StyleWriters aren't supported" under a
   table of supported printers).
4. **Confident.** No "untested", "should work", "never tried" or "this part is new". Test
   status belongs in Linear and the engineering docs. One exception: the wiki's Supported
   Printers table marks a printer not yet confirmed on paper **Yes\***, with a footnote asking
   owners to report it, and the settings page shows those same printers one line under
   Status: "Expected to work, but not yet confirmed on this model." Nowhere else on the page:
   not the Printers list, the sidebar or a status name. Drop the star, and the line, once one
   prints.
5. **Labels where a label will do.** Headings, table headers and list leads: "Port", not "Where
   it is".
6. **Plain and short.** One idea per sentence, with no lists packed into a sentence behind a
   colon.
7. **What it does, not how it changed.** No "same", "now", "new" or "no longer" about
   AirWriter's own history. The change goes in the commit and the PR.

## Words

| Use | Not |
|---|---|
| AirWriter | the AirWriter, the board, the dongle |
| phones and computers | iPhone, iPad and Mac (except in per-platform steps) |
| vintage Macs | old Macs |
| connection, or the card's name | way in |
| how it connects ("a LaserWriter on AppleTalk") | PostScript, QuickDraw (to sort printers) |
| vintage Mac owners | any one forum's name |
| printer port, AppleTalk port (rev A) | J2, J4, LocalTalk port, serial port |
| port 1, port 2 (rev 2026.11 and AirWriter LC, as the case says) | J2, J4, printer port, socket |
| LocalTalk (the card for a Mac's cable on rev 2026.11) | AppleTalk port |
| test button | test dot |
| settings page | web UI, dashboard, the page |
| switch on, switch off | power on, power up |
| last active, connected, found | heard, seen, listening: AirWriter has no ears or eyes |
| ImageWriter, LaserWriter | IW, LW |

## Mechanics

- **American English:** color, gray, canceled, center.
- **No em dashes.** Use commas, periods or parentheses.
- **A real ellipsis** (…), not three periods. Curly quotes and apostrophes in the page.
- **Numbers:** digits for counts and measurements (4 printers, 300 dpi, 8 seconds), and "about
  a minute" for waits.
- **Case:** buttons and pane names in Title Case. Help text and notice lines in sentence case.

## Tells to cut

- A clause ending on a stranded word: "what it is", "print to", "send them".
- Personified objects (see principle 2), and figures like "drawn as" and "never as".
- Colon reveals, triplets, and "not X, but Y".
- Hedges and fillers: should, may, just, simply, basically.
- An aside that makes a general action sound narrow: "set the model of one AirWriter couldn't
  identify" for "set a printer's model".
- Saying the obvious: "One page prints at a time."

## Before and after

| Before | After |
|---|---|
| AirWriter identifies the printer on its port at startup, whenever the printer comes back… | Connect the printer and switch it on. It shows up in **Printers**. |
| The Printers section of the settings page holds the list | Your printers are listed under **Printers** on the settings page. |
| Set the model of one AirWriter couldn't identify | Set a printer's model. |
| Pages print on the paper size the printer reports. | Pages print on the paper in the LaserWriter's tray. |
| Something on the printer port didn't say what it is. | Unrecognized printer on the printer port |
| ImageWriter LQ: should work, untested | ImageWriter LQ: Yes |
| Where it is | Port |
| One page prints at a time. | (cut) |

## Before publishing

Read it as someone with an ImageWriter and an iPhone who has never heard of AppleTalk. Then search
the text for: `speaks`, `asks`, `tells`, `says`, `reports`, `untested`, `old Mac`, `iPhone, iPad`,
`way in`, `—`, and lines ending in ` is.`, ` to.` or ` them.`
