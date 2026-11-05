// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
"use strict";

const crypto = require("node:crypto");
const fs = require("node:fs");
const http = require("node:http");
const net = require("node:net");
const path = require("node:path");
const { promisify } = require("node:util");

const [nodeMajor, nodeMinor] = process.versions.node.split(".").map(Number);
if (nodeMajor < 22 || (nodeMajor === 22 && nodeMinor < 13)) {
  throw new Error("Node.js 22.13 or newer is required for the built-in SQLite database.");
}

const { DatabaseSync } = require("node:sqlite");

const scrypt = promisify(crypto.scrypt);
const root = __dirname;
const port = Number(process.env.PORT || 80);
const host = process.env.HOST || "0.0.0.0";
const allowedLanCidr = process.env.ALLOWED_LAN_CIDR || "192.168.0.0/24";
const databasePath = path.resolve(process.env.DATABASE_PATH || path.join(root, "data", "mop-router.sqlite"));
const production = process.env.NODE_ENV === "production";
const sessionCookie = "employee_session";
const sessionLifetimeMs = 8 * 60 * 60 * 1000;
const rateLimitWindowMs = 15 * 60 * 1000;
const maxLoginAttempts = 5;
const adminUsername = "admin";
const sessions = new Map();
const loginAttempts = new Map();

if (!Number.isInteger(port) || port < 1 || port > 65535) {
  throw new Error("PORT must be a valid TCP port.");
}
if (production && process.env.HTTPS_TERMINATED !== "1") {
  throw new Error("Production requires HTTPS at the server or a trusted HTTPS proxy.");
}

function ipv4ToInteger(address) {
  if (net.isIP(address) !== 4) return null;
  return address.split(".").reduce((value, octet) => (value * 256) + Number(octet), 0) >>> 0;
}

function parseIpv4Cidr(value) {
  const match = /^([^/]+)\/(\d{1,2})$/.exec(value);
  if (!match) throw new Error("ALLOWED_LAN_CIDR must be an IPv4 CIDR such as 192.168.0.0/24.");
  const address = ipv4ToInteger(match[1]);
  const prefix = Number(match[2]);
  if (address === null || prefix > 32) {
    throw new Error("ALLOWED_LAN_CIDR must be a valid IPv4 CIDR.");
  }
  const mask = prefix === 0 ? 0 : (0xffffffff << (32 - prefix)) >>> 0;
  return { mask, network: address & mask };
}

const allowedLan = parseIpv4Cidr(allowedLanCidr);

function isAllowedClient(address) {
  if (address === "127.0.0.1" || address === "::1") return true;
  const ipv4Address = address && address.startsWith("::ffff:") ? address.slice(7) : address;
  if (ipv4Address === "127.0.0.1") return true;
  const client = ipv4ToInteger(ipv4Address || "");
  return client !== null && (client & allowedLan.mask) === allowedLan.network;
}

fs.mkdirSync(path.dirname(databasePath), { recursive: true, mode: 0o700 });
const database = new DatabaseSync(databasePath);
database.exec("PRAGMA journal_mode = WAL; PRAGMA busy_timeout = 5000;");
database.exec(`
  CREATE TABLE IF NOT EXISTS admin_account (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    username TEXT NOT NULL CHECK (username = 'admin'),
    password_salt BLOB NOT NULL,
    password_hash BLOB NOT NULL,
    must_change_password INTEGER NOT NULL CHECK (must_change_password IN (0, 1)),
    updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
  )
`);

if (!database.prepare("SELECT id FROM admin_account WHERE id = 1").get()) {
  const initialSalt = crypto.randomBytes(16);
  const initialHash = crypto.scryptSync("admin", initialSalt, 64);
  database.prepare(`
    INSERT INTO admin_account (id, username, password_salt, password_hash, must_change_password)
    VALUES (1, ?, ?, ?, 1)
  `).run(adminUsername, initialSalt, initialHash);
}

function getAdminAccount() {
  const account = database.prepare(`
    SELECT username, password_salt, password_hash, must_change_password
    FROM admin_account WHERE id = 1
  `).get();
  if (!account || account.username !== adminUsername) {
    throw new Error("The router administration account is missing or invalid.");
  }
  return account;
}

function sendJson(response, status, body, extraHeaders = {}) {
  response.writeHead(status, {
    "Content-Type": "application/json; charset=utf-8",
    "Cache-Control": "no-store",
    ...securityHeaders(),
    ...extraHeaders
  });
  response.end(JSON.stringify(body));
}

function securityHeaders(nonce) {
  return {
    "X-Content-Type-Options": "nosniff",
    "X-Frame-Options": "DENY",
    "Referrer-Policy": "no-referrer",
    "Content-Security-Policy": `default-src 'self'; script-src 'self' 'nonce-${nonce || "none"}'; style-src 'self' 'nonce-${nonce || "none"}'; connect-src 'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'`
  };
}

function sendPage(response, filePath) {
  fs.readFile(path.join(root, filePath), (error, content) => {
    if (error) {
      sendJson(response, 500, { error: "server_error" });
      return;
    }

    const nonce = crypto.randomBytes(18).toString("base64");
    const page = content
      .toString("utf8")
      .replace(/<script>/g, `<script nonce="${nonce}">`)
      .replace(/<style>/g, `<style nonce="${nonce}">`)
      .replace("</body>", '<script src="/app.js" defer></script></body>');
    response.writeHead(200, {
      "Content-Type": "text/html; charset=utf-8",
      "Cache-Control": "no-store",
      ...securityHeaders(nonce)
    });
    response.end(page);
  });
}

function sendAppScript(response) {
  fs.readFile(path.join(root, "app.js"), (error, content) => {
    if (error) {
      sendJson(response, 500, { error: "server_error" });
      return;
    }
    response.writeHead(200, {
      "Content-Type": "text/javascript; charset=utf-8",
      "Cache-Control": "no-store",
      "X-Content-Type-Options": "nosniff"
    });
    response.end(content);
  });
}

function readJson(request) {
  return new Promise((resolve, reject) => {
    let body = "";
    let size = 0;
    let tooLarge = false;
    request.setEncoding("utf8");

    request.on("data", (chunk) => {
      size += Buffer.byteLength(chunk, "utf8");
      if (size > 2048) {
        tooLarge = true;
      } else {
        body += chunk;
      }
    });
    request.on("end", () => {
      if (tooLarge) {
        reject(Object.assign(new Error("Request body too large"), { status: 413 }));
        return;
      }
      try {
        resolve(JSON.parse(body));
      } catch {
        reject(Object.assign(new Error("Invalid JSON"), { status: 400 }));
      }
    });
    request.on("error", reject);
  });
}

function requestCookies(request) {
  const cookies = new Map();
  for (const pair of (request.headers.cookie || "").split(";")) {
    const separator = pair.indexOf("=");
    if (separator > 0) {
      cookies.set(pair.slice(0, separator).trim(), pair.slice(separator + 1).trim());
    }
  }
  return cookies;
}

function getSession(request) {
  const id = requestCookies(request).get(sessionCookie);
  const session = id && sessions.get(id);
  if (!session) return null;
  if (session.expiresAt <= Date.now()) {
    sessions.delete(id);
    return null;
  }
  return { id, ...session };
}

function setSessionCookie(response, id, maxAge) {
  const secure = production ? "; Secure" : "";
  response.setHeader(
    "Set-Cookie",
    `${sessionCookie}=${id}; HttpOnly; SameSite=Strict; Path=/; Max-Age=${maxAge}${secure}`
  );
}

function sendAuthenticatedPage(request, response, filePath) {
  const session = getSession(request);
  if (!session) {
    response.writeHead(302, { Location: "/" });
    response.end();
    return;
  }
  if (session.mustChangePassword && filePath !== "settings.html") {
    response.writeHead(302, { Location: "/settings/account-password" });
    response.end();
    return;
  }
  sendPage(response, filePath);
}

function isSameOrigin(request) {
  const origin = request.headers.origin;
  const hostHeader = request.headers.host;
  if (!origin || !hostHeader) return false;
  try {
    return new URL(origin).host.toLowerCase() === hostHeader.toLowerCase();
  } catch {
    return false;
  }
}

function isRateLimited(ip) {
  const now = Date.now();
  const attempts = loginAttempts.get(ip);
  if (!attempts || now - attempts.startedAt >= rateLimitWindowMs) {
    loginAttempts.set(ip, { startedAt: now, count: 1 });
    return false;
  }
  attempts.count += 1;
  return attempts.count > maxLoginAttempts;
}

function cleanExpiredEntries() {
  const now = Date.now();
  for (const [id, session] of sessions) {
    if (session.expiresAt <= now) sessions.delete(id);
  }
  for (const [ip, attempts] of loginAttempts) {
    if (now - attempts.startedAt >= rateLimitWindowMs) loginAttempts.delete(ip);
  }
}

setInterval(cleanExpiredEntries, 60 * 1000).unref();

const server = http.createServer(async (request, response) => {
  const url = new URL(request.url || "/", "http://localhost");

  if (request.method === "GET" && url.pathname === "/app.js") {
    sendAppScript(response);
    return;
  }

  if (!isAllowedClient(request.socket.remoteAddress || "")) {
    sendJson(response, 403, { error: "lan_only" });
    return;
  }

  if (request.method === "GET" && url.pathname === "/") {
    const session = getSession(request);
    if (session) {
      response.writeHead(302, {
        Location: session.mustChangePassword ? "/settings/account-password" : "/dashboard"
      });
      response.end();
      return;
    }
    sendPage(response, "index.html");
    return;
  }

  if (request.method === "GET" && url.pathname === "/dashboard") {
    sendAuthenticatedPage(request, response, "dashboard.html");
    return;
  }

  if (request.method === "GET" && url.pathname === "/devices") {
    sendAuthenticatedPage(request, response, "devices.html");
    return;
  }

  if (request.method === "GET" && url.pathname === "/sms") {
    sendAuthenticatedPage(request, response, "sms.html");
    return;
  }

  const settingsPath = /^\/settings(?:\/([a-z-]+))?$/.exec(url.pathname);
  if (request.method === "GET" && settingsPath) {
    const setting = settingsPath[1] || "";
    const validSettings = new Set([
      "account-password",
      "admin-password",
      "wifi",
      "radio",
      "lan",
      "connection",
      "firmware",
      "system"
    ]);
    if (setting && !validSettings.has(setting)) {
      sendJson(response, 404, { error: "not_found" });
      return;
    }
    const session = getSession(request);
    if (!session) {
      response.writeHead(302, { Location: "/" });
      response.end();
      return;
    }
    if (session.mustChangePassword && setting !== "account-password") {
      response.writeHead(302, { Location: "/settings/account-password" });
      response.end();
      return;
    }
    sendPage(response, "settings.html");
    return;
  }

  if (request.method === "GET" && url.pathname === "/api/session") {
    const session = getSession(request);
    if (!session) {
      sendJson(response, 401, { error: "unauthorized" });
      return;
    }
    sendJson(response, 200, {
      language: session.language,
      mustChangePassword: session.mustChangePassword,
      username: adminUsername
    });
    return;
  }

  if (request.method === "POST" && url.pathname === "/api/login") {
    if (isRateLimited(request.socket.remoteAddress || "unknown")) {
      sendJson(response, 429, { error: "rate_limited" });
      return;
    }

    try {
      const body = await readJson(request);
      const submittedUsername = body && body.username;
      const submittedPassword = body && body.password;
      const language = body && body.language;

      if (
        submittedUsername !== adminUsername ||
        typeof submittedPassword !== "string" ||
        submittedPassword.length === 0 ||
        Buffer.byteLength(submittedPassword, "utf8") > 1024
      ) {
        sendJson(response, 400, { error: "invalid_format" });
        return;
      }

      const account = getAdminAccount();
      const candidate = await scrypt(submittedPassword, account.password_salt, 64);
      const credentialsMatch =
        crypto.timingSafeEqual(candidate, Buffer.from(account.password_hash));

      if (!credentialsMatch) {
        sendJson(response, 401, { error: "invalid_credentials" });
        return;
      }

      loginAttempts.delete(request.socket.remoteAddress || "unknown");
      const id = crypto.randomBytes(32).toString("base64url");
      const safeLanguage = ["ar", "en", "fr", "es"].includes(language) ? language : "ar";
      const mustChangePassword = account.must_change_password === 1;
      sessions.clear();
      sessions.set(id, {
        language: safeLanguage,
        expiresAt: Date.now() + sessionLifetimeMs,
        mustChangePassword
      });
      setSessionCookie(response, id, Math.floor(sessionLifetimeMs / 1000));
      sendJson(response, 200, {
        redirectUrl: mustChangePassword ? "/settings/account-password" : "/dashboard",
        mustChangePassword
      });
    } catch (error) {
      if (response.destroyed || response.writableEnded) return;
      const status = Number.isInteger(error.status) ? error.status : 500;
      sendJson(response, status, { error: status === 413 ? "request_too_large" : "server_error" });
    }
    return;
  }

  if (request.method === "POST" && url.pathname === "/api/change-password") {
    if (!isSameOrigin(request)) {
      sendJson(response, 403, { error: "invalid_origin" });
      return;
    }
    const session = getSession(request);
    if (!session) {
      sendJson(response, 401, { error: "unauthorized" });
      return;
    }

    try {
      const body = await readJson(request);
      const currentPassword = body && body.currentPassword;
      const newPassword = body && body.newPassword;
      if (
        typeof currentPassword !== "string" ||
        typeof newPassword !== "string" ||
        Buffer.byteLength(newPassword, "utf8") > 1024 ||
        Array.from(newPassword).length < 12
      ) {
        sendJson(response, 400, { error: "invalid_password" });
        return;
      }

      const account = getAdminAccount();
      const currentVerifier = await scrypt(currentPassword, account.password_salt, 64);
      if (!crypto.timingSafeEqual(currentVerifier, Buffer.from(account.password_hash))) {
        sendJson(response, 401, { error: "invalid_current_password" });
        return;
      }

      const newSalt = crypto.randomBytes(16);
      const newVerifier = await scrypt(newPassword, newSalt, 64);
      database.prepare(`
        UPDATE admin_account
        SET password_salt = ?, password_hash = ?, must_change_password = 0, updated_at = CURRENT_TIMESTAMP
        WHERE id = 1
      `).run(newSalt, newVerifier);

      for (const id of sessions.keys()) {
        if (id !== session.id) sessions.delete(id);
      }
      sessions.get(session.id).mustChangePassword = false;
      sendJson(response, 200, { ok: true, redirectUrl: "/dashboard" });
    } catch (error) {
      if (response.destroyed || response.writableEnded) return;
      const status = Number.isInteger(error.status) ? error.status : 500;
      sendJson(response, status, status === 413 ? { error: "request_too_large" } : { error: "server_error" });
    }
    return;
  }

  if (request.method === "POST" && url.pathname === "/api/logout") {
    const session = getSession(request);
    if (session) sessions.delete(session.id);
    setSessionCookie(response, "", 0);
    sendJson(response, 200, { redirectUrl: "/" });
    return;
  }

  sendJson(response, 404, { error: "not_found" });
});

server.listen(port, host, () => {
  console.log(`Employee sign-in server listening on http://${host}:${port}`);
});
