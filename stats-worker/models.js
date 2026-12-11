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

// Printers on AppleTalk that are not LaserWriters: an ImageWriter II with
// Apple's LocalTalk Option Card, which the board names by its port model
// (W-1090; printers_describe in firmware/components/printers/printers.c).
export const APPLETALK_IMAGEWRITERS = ["ImageWriter II"];

// What the public page calls an AppleTalk printer whose product name is not
// on either list above.
export const OTHER_APPLETALK = "Other LaserWriter";

// Each model's icon, Apple's: a file name in
// firmware/components/ipp_server/icons/ (assets.mjs copies them beside the
// page). The port's follow pr_icon() in printers_core.c.
export const PORT_ICONS = {
  "ImageWriter II": "icon",
  "ImageWriter LQ": "iwlq",
  "ImageWriter": "icon",
  "StyleWriter": "sworiginal",
  "StyleWriter II": "sw2",
  "StyleWriter 1200": "sw1200",
  "Color StyleWriter 1500": "csw1500",
  "Color StyleWriter 2200": "csw2200",
  "Color StyleWriter 2400": "stylewriter",
  "Color StyleWriter 2500": "stylewriter",
  "Personal LaserWriter 300": "lw4600",
  "Personal LaserWriter LS": "plwls",
  "LaserWriter Select 300": "lwselect",
};

// k_lw_icons in printers_core.c, row for row: the first name a product starts
// with wins. test/page.test.js fails if the two differ.
export const LW_ICONS = [
  ["Color LaserWriter", "clw"],
  ["LaserWriter 12/640", "lw12640"],
  ["LaserWriter 16/600", "lwpro600"],
  ["LaserWriter 4/600", "lw4600"],
  ["LaserWriter 8500", "lw8500"],
  ["LaserWriter II", "lw2"],
  ["LaserWriter Personal 320", "lw4600"],
  ["LaserWriter Personal", "plw"],
  ["LaserWriter Plus", "lw"],
  ["LaserWriter Pro 400", "lwpro400"],
  ["LaserWriter Pro 405", "lwpro400"],
  ["PC-PR3000PS", "lwpro400"],
  ["LaserWriter Pro 600", "lwpro600"],
  ["LaserWriter Pro 630", "lwpro600"],
  ["LaserWriter Pro 810", "lwpro810"],
  ["LaserWriter Select", "lwselect"],
];
// A LaserWriter that is none of those, the first LaserWriter and "Other
// LaserWriter" included.
export const LW_ICON_OTHER = "lw2";

export function iconFor(model) {
  if (Object.hasOwn(PORT_ICONS, model)) return PORT_ICONS[model];
  const name = String(model);
  if (name === "LaserWriter") return "lw";
  const row = LW_ICONS.find(([product]) => name.startsWith(product));
  return row ? row[1] : LW_ICON_OTHER;
}
