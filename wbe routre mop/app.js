// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
"use strict";

(() => {
  const pageNonce = document.querySelector("script[nonce]")?.nonce;
  let navigationInProgress = false;
  const supportedLanguages = ["ar", "en", "fr", "es"];
  const languageKey = "mop-language";

  function getStoredLanguage() {
    const language = localStorage.getItem(languageKey);
    return supportedLanguages.includes(language) ? language : null;
  }

  function applyPersistentLanguage() {
    const language = getStoredLanguage();
    if (!language) return null;
    document.documentElement.lang = language;
    document.documentElement.dir = language === "ar" ? "rtl" : "ltr";
    const languageSelect = document.getElementById("language-select");
    if (languageSelect) languageSelect.value = language;
    return language;
  }

  async function navigate(href, { replace = false, updateHistory = true } = {}) {
    const target = new URL(href, window.location.href);
    if (target.origin !== window.location.origin) {
      window.location.assign(target.href);
      return;
    }

    if (navigationInProgress) return;
    navigationInProgress = true;

    try {
      const response = await fetch(target.href, {
        cache: "no-store",
        credentials: "same-origin"
      });
      if (!response.ok) throw new Error(`Page navigation failed with status ${response.status}`);

      const responseUrl = new URL(response.url);
      const source = await response.text();
      const nextDocument = new DOMParser().parseFromString(source, "text/html");
      const inlineScripts = [...nextDocument.body.querySelectorAll("script:not([src])")];
      nextDocument.body.querySelectorAll("script").forEach(script => script.remove());

      if (updateHistory) {
        const historyUrl = `${responseUrl.pathname}${responseUrl.search}${responseUrl.hash}`;
        if (replace) history.replaceState({ mop: true }, "", historyUrl);
        else history.pushState({ mop: true }, "", historyUrl);
      } else if (responseUrl.href !== target.href) {
        history.replaceState({ mop: true }, "", `${responseUrl.pathname}${responseUrl.search}${responseUrl.hash}`);
      }

      document.documentElement.lang = nextDocument.documentElement.lang || "ar";
      document.documentElement.dir = nextDocument.documentElement.dir || "rtl";
      document.title = nextDocument.title;

      const nextTheme = nextDocument.head.querySelector('meta[name="theme-color"]');
      const currentTheme = document.head.querySelector('meta[name="theme-color"]');
      if (nextTheme && currentTheme) currentTheme.content = nextTheme.content;

      document.head.querySelectorAll("style[data-spa-page]").forEach(style => style.remove());
      nextDocument.head.querySelectorAll("style").forEach(style => {
        const pageStyle = document.createElement("style");
        pageStyle.dataset.spaPage = "";
        pageStyle.nonce = pageNonce;
        pageStyle.textContent = style.textContent;
        document.head.append(pageStyle);
      });

      document.body.innerHTML = nextDocument.body.innerHTML;
      applyPersistentLanguage();

      for (const sourceScript of inlineScripts) {
        const pageScript = document.createElement("script");
        pageScript.type = "module";
        pageScript.nonce = pageNonce;
        pageScript.textContent = sourceScript.textContent;
        document.body.append(pageScript);
      }

      applyPersistentLanguage();
      window.dispatchEvent(new CustomEvent("mop:page-loaded", { detail: { href: target.href } }));
    } catch (error) {
      console.error(error);
      window.location.assign(target.href);
    } finally {
      navigationInProgress = false;
    }
  }

  document.addEventListener("click", event => {
    const sectionTrigger = event.target.closest("[data-section-trigger]");
    if (
      sectionTrigger &&
      !sectionTrigger.matches("a[href]") &&
      !event.defaultPrevented &&
      event.button === 0 &&
      !event.metaKey &&
      !event.ctrlKey &&
      !event.shiftKey &&
      !event.altKey
    ) {
      const section = sectionTrigger.dataset.sectionTrigger;
      const panel = section
        ? document.getElementById(section) || document.querySelector(`[data-section="${section}"]`)
        : null;

      if (panel) {
        event.preventDefault();
        document.querySelectorAll("[data-section]").forEach(candidate => {
          const active = candidate === panel;
          candidate.hidden = !active;
          candidate.classList.toggle("is-active", active);
        });
        document.querySelectorAll("[data-section-trigger]").forEach(trigger => {
          const active = trigger === sectionTrigger;
          trigger.setAttribute("aria-expanded", String(active));
          trigger.classList.toggle("is-active", active);
        });

        const settingsMenu = document.getElementById("settings-menu");
        if (settingsMenu) settingsMenu.hidden = false;
        return;
      }
    }

    const anchor = event.target.closest("a[href]");
    if (
      !anchor ||
      event.defaultPrevented ||
      event.button !== 0 ||
      event.metaKey ||
      event.ctrlKey ||
      event.shiftKey ||
      event.altKey ||
      anchor.target ||
      anchor.hasAttribute("download")
    ) return;

    const target = new URL(anchor.href, window.location.href);
    if (target.origin !== window.location.origin) return;
    event.preventDefault();
    navigate(target.href);
  });

  window.addEventListener("popstate", () => navigate(window.location.href, { updateHistory: false }));
  applyPersistentLanguage();
  window.MOPRouter = { navigate };
})();
