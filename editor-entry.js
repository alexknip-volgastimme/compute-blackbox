// SPDX-License-Identifier: GPL-3.0-only
if(new URLSearchParams(location.search).get("demo")==="1")
  await import("./demo-page.js?v=usage-6");
else await import("./editor-page.js?v=usage-6");
