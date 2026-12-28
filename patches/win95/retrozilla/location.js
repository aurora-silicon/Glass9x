    // Glass9x: the new HTML root exists before the parser runs page scripts.
    // Use only an ordinary script in the document, never a chrome callback.
    try {
      if (aRequest && aLocation && aWebProgress.DOMWindow == content &&
          (aLocation.schemeIs("https") || aLocation.schemeIs("http") ||
           aLocation.spec == "file:///C:/RETRO/START.HTM")) {
        var g9Doc = aWebProgress.DOMWindow.document;
        if (g9Doc.contentType == "text/html" && g9Doc.documentURI == aLocation.spec &&
            g9Doc.documentElement && !g9Doc.body) {
          var g9Script = g9Doc.createElement("script");
          g9Script.type = "text/javascript";
          g9Script.appendChild(g9Doc.createTextNode(G9_CONTENT_SOURCE));
          g9Doc.documentElement.appendChild(g9Script);
          g9Doc.documentElement.removeChild(g9Script);
        }
      }
    } catch (g9Error) {
      // A cancelled navigation must not break the existing location handler.
    }
