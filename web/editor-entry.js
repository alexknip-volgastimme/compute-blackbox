// SPDX-License-Identifier: GPL-3.0-only
if(new URLSearchParams(location.search).get("demo")==="1")
  await import("./demo-page.js?v=llfx-update-078");
else await import("./editor-page.js?v=llfx-update-078");
