// SPDX-License-Identifier: GPL-3.0-or-later
//
// The printer model names the public page may show. A name that is not here
// never reaches stats.json.

// AirWriter's own names for the printers on its port: pr_model_name() in
// firmware/components/printers/printers_core.c, which takes the StyleWriters'
// from stylewriter/sw_model.c and the QuickDraw LaserWriters' from
// qdlaser/qd_model.c. test/count.test.js reads those three files and fails if
// this list differs from them.
export const PORT_MODELS = [
  "ImageWriter II",
  "ImageWriter LQ",
  "ImageWriter",
  "StyleWriter",
  "StyleWriter II",
  "StyleWriter 1200",
  "Color StyleWriter 1500",
  "Color StyleWriter 2200",
  "Color StyleWriter 2400",
  "Color StyleWriter 2500",
  "Personal LaserWriter 300",
  "Personal LaserWriter LS",
  "LaserWriter Select 300",
];

// Apple's PostScript LaserWriters by the product name each gives over
// AppleTalk, spelled as Apple's printer descriptions spell them (the list in
// tools/rip/test/test_printers.c's test_icons). Only "LaserWriter Personal
// NTR" has been read off a real printer.
export const APPLETALK_MODELS = [
  "LaserWriter",
  "LaserWriter Plus",
  "LaserWriter II NT",
  "LaserWriter II NTX",
  "LaserWriter IIf",
  "LaserWriter IIg",
  "LaserWriter Personal NT",
  "LaserWriter Personal NTR",
  "LaserWriter Personal 320",
  "LaserWriter 4/600 PS",
  "LaserWriter Select 360",
  "LaserWriter Select 360f",
  "LaserWriter Select 610",
  "LaserWriter Pro 400",
  "LaserWriter Pro 405",
  "PC-PR3000PS/4",
  "PC-PR3000PS/4F",
  "LaserWriter Pro 600",
  "LaserWriter Pro 630",
  "LaserWriter 16/600 PS",
  "LaserWriter 16/600 PS Fax",
  "LaserWriter 16/600 PS-J",
  "LaserWriter Pro 810",
  "LaserWriter Pro 810f",
  "LaserWriter 12/640 PS",
  "LaserWriter 8500",
  "Color LaserWriter 12/600 PS",
  "Color LaserWriter 12/600 PS-J",
  "Color LaserWriter 12/660 PS",
];

// What the public page calls an AppleTalk printer whose product name is not
// on the list above.
export const OTHER_APPLETALK = "Other LaserWriter";
