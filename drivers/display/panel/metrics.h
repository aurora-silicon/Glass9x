/* SPDX-License-Identifier: MIT */
#ifndef G9_METRICS_H
#define G9_METRICS_H

/* Win9x caches the desktop font separately from LOGPIXELS. Preserve
 * larger user choices. Metrics are pixel sizes, not point sizes. */
static int g9_face(LOGFONTA *f, LONG minimum) {
    if (f->lfHeight <= -minimum || f->lfHeight >= minimum)
        return 0;
    f->lfHeight = -minimum;
    f->lfWidth = 0;
    lstrcpyA(f->lfFaceName, "Arial");
    return 1;
}
static int g9_minimum(int *v, int minimum) {
    if (*v >= minimum)
        return 0;
    *v = minimum;
    return 1;
}
static int g9_metrics(NONCLIENTMETRICSA *n, ICONMETRICSA *i, int apply) {
    n->cbSize = sizeof *n;
    i->cbSize = sizeof *i;
    if (!SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof *n, n, 0) ||
        !SystemParametersInfoA(SPI_GETICONMETRICS, sizeof *i, i, 0))
        return 0;
    if (!apply)
        return 1;
    int a = g9_face(&n->lfCaptionFont, 22);
    a |= g9_face(&n->lfSmCaptionFont, 20);
    a |= g9_face(&n->lfMenuFont, 22);
    a |= g9_face(&n->lfStatusFont, 22);
    a |= g9_face(&n->lfMessageFont, 22);
    a |= g9_minimum(&n->iCaptionWidth, 34);
    a |= g9_minimum(&n->iCaptionHeight, 36);
    a |= g9_minimum(&n->iSmCaptionWidth, 26);
    a |= g9_minimum(&n->iSmCaptionHeight, 28);
    a |= g9_minimum(&n->iMenuWidth, 36);
    a |= g9_minimum(&n->iMenuHeight, 36);
    a |= g9_minimum(&n->iScrollWidth, 30);
    a |= g9_minimum(&n->iScrollHeight, 30);
    int b = g9_face(&i->lfFont, 22);
    b |= g9_minimum(&i->iHorzSpacing, 150);
    b |= g9_minimum(&i->iVertSpacing, 138);
    UINT flags = SPIF_UPDATEINIFILE | SPIF_SENDCHANGE;
    if (a && !SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof *n, n, flags))
        return 0;
    if (b && !SystemParametersInfoA(SPI_SETICONMETRICS, sizeof *i, i, flags))
        return 0;
    return 1;
}
#endif
