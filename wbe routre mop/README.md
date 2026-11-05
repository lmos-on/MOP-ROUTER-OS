# Employee sign-in

This project uses a small Node.js server for authentication; do not open `index.html` directly or host these files as a static-only site.

## Run locally on Windows PowerShell

Node.js 22.13 or newer is required. By default, the server listens on all network interfaces (`0.0.0.0`) on HTTP port 80, while restricting requests to the configured private LAN (`192.168.0.0/24` by default). Set `ALLOWED_LAN_CIDR` to your actual LAN subnet if it differs, then start the server:

```powershell
$env:HOST = "0.0.0.0"
$env:PORT = "80"
$env:ALLOWED_LAN_CIDR = "192.168.0.0/24"
node .\server.js
```

On Windows, allow inbound TCP port 80 only from the local subnet using an elevated PowerShell prompt: `New-NetFirewallRule -DisplayName "MOP Router OS LAN HTTP" -Direction Inbound -Action Allow -Protocol TCP -LocalPort 80 -RemoteAddress LocalSubnet -Profile Any`. Open `http://127.0.0.1` on the server computer, or use its LAN address from a device on the allowed subnet. The fixed application username is `admin`. On the first run, the initial password is `admin` and the application requires changing it before other pages are available. Choose a unique password of at least 12 characters. Its scrypt hash and salt are stored in `data/mop-router.sqlite`; the clear-text password is not stored. The username cannot be changed through the application.

The authenticated interface uses separate pages for network usage (`/dashboard`), connected devices (`/devices`), SMS (`/sms`), and settings. Each setting has its own route under `/settings` (for example `/settings/wifi` and `/settings/lan`); use the sidebar menu or the page's back link to navigate.

The configured LAN range is enforced by the application for the login page, API, and authenticated pages. Keep the router's WAN-side administration and inbound port forwarding disabled; this application cannot change the physical router firewall. This is an HTTP application, not a DNS or DHCP server, so it does not open ports 53 or 67/68. The app uses only its configured TCP web port (80 by default). Production deployments require HTTPS on port 443, including when TLS is terminated by a trusted reverse proxy; restrict both the proxy and its backend to the LAN.

## Deployment notes

- Use HTTPS in production and set `NODE_ENV=production` and `HTTPS_TERMINATED=1` only when HTTPS is enforced by the server or a trusted reverse proxy.
- If a reverse proxy must reach the Node.js process, set `HOST` explicitly and restrict access to that process through the proxy/firewall. Do not trust forwarded client-IP headers; the LAN check uses the direct peer address.
- Keep the generated `data` directory and SQLite database private, backed up securely, and excluded from source control.
- Sessions and rate limits are held in memory. Restarting the process invalidates sessions; use a shared session store and shared rate limiter before running multiple server instances.
- The bootstrap password is intentionally forced to change on the first sign-in. Never expose the bootstrap credential or this HTTP development server to the public internet.

## Router integration status

The administration pages use the MOP® Router OS identity and are a front-end for this application's employee sign-in. `server.js` does not connect to a physical router and currently has no router-management API. The supplied product description does not specify an API or protocol. Device lists, traffic counters, SIM messages, configuration changes, access-control rules, firmware checks, and maintenance actions therefore remain unavailable; the pages deliberately show no sample router data and disable controls that could otherwise imply a successful change.

To implement live management for a specific router, first identify its manufacturer, exact model and firmware version, then provide its documented local API/protocol, authentication requirements, and a secure network path from the Node.js server to the router. These details determine which read/write operations are supported and how to implement them safely. Do not expose router credentials in browser code or send them to an untrusted service.
