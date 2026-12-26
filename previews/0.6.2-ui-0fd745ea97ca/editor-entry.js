// SPDX-License-Identifier: GPL-3.0-only
if(new URLSearchParams(location.search).get("demo")==="1")
  await import("./demo-page.js?v=ui-062-nam-notice");
else await import("./editor-page.js?v=ui-062-nam-notice");
