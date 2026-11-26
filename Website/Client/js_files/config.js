// Name : Abdulhamid Siad
// Date : 22/11/26
// where the dashboard gets its data from, my own server (it talks to AWS)
// no token in here anymore, the server keeps it
const CONFIG = {
    baseUrl: "https://localhost:7125"
};

// demo mode: on when the site is on Cloudflare Pages (pages.dev) or the url has ?demo
// it reads recorded data from demo-data.json instead of asking the server
const DEMO = location.hostname.endsWith(".pages.dev") || new URLSearchParams(location.search).has("demo");
