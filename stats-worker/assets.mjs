// SPDX-License-Identifier: GPL-3.0-or-later
//
// Fills public/img with the page's pictures: Apple's icon for each printer
// (the firmware's, firmware/components/ipp_server/icons) and the AirWriter
// (the settings page's). wrangler runs it before a deploy and `wrangler dev`.

import { mkdirSync, rmSync, copyFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { PORT_ICONS, LW_ICONS, LW_ICON_OTHER } from "./models.js";

const at = (p) => fileURLToPath(new URL(p, import.meta.url));
const out = at("./public/img/");

export const icons = () => [...new Set([
  ...Object.values(PORT_ICONS), ...LW_ICONS.map(([, icon]) => icon), "lw", LW_ICON_OTHER,
])].sort();
export const iconFile = (name) => at(`../firmware/components/ipp_server/icons/${name}-128.png`);

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  rmSync(at("./public/"), { recursive: true, force: true });
  mkdirSync(out, { recursive: true });
  for (const name of icons()) copyFileSync(iconFile(name), out + name + ".png");
  copyFileSync(at("../tools/webui/airwriter.webp"), out + "airwriter.webp");
  console.log(`public/img: ${icons().length} icons and the AirWriter`);
}
