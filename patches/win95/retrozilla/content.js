// Runs in the web page. Keep the selector library private to this closure.
(function (find) {
  if (!Array.isArray) {
    Array.isArray = function (value) {
      return Object.prototype.toString.call(value) === "[object Array]";
    };
  }
  if (!String.prototype.trim) {
    String.prototype.trim = function () {
      return String(this).replace(/^\s+|\s+$/g, "");
    };
  }
  if (typeof NodeList !== "undefined" && !NodeList.prototype.forEach) {
    NodeList.prototype.forEach = Array.prototype.forEach;
  }

  function queryAll(selector) {
    return find(String(selector), this);
  }
  function query(selector) {
    return queryAll.call(this, selector)[0] || null;
  }
  function install(target) {
    if (!target.querySelector) target.querySelector = query;
    if (!target.querySelectorAll) target.querySelectorAll = queryAll;
  }
  install(document);
  var proto = Element.prototype;
  install(proto);
  if (!proto.matches) {
    proto.matches = function (selector) {
      return find.matchesSelector(this, String(selector));
    };
  }
  if (!proto.closest) {
    proto.closest = function (selector) {
      for (var p = this; p && p.nodeType === 1; p = p.parentNode) {
        if (p.matches(selector)) return p;
      }
      return null;
    };
  }
})(window.Sizzle.noConflict());
