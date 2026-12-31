.pragma library

// ADR-0017 §15: the measured and residual bands have a 0.3 fill between two 1 px edges.
const fillOpacity = 0.3;
const channels = ["r", "g", "b"];
const pixelTolerance = 2 / 255;

function matchesBlend(pixel, ink, background, opacity) {
    return channels.every(c =>
        Math.abs(pixel[c] - (background[c] + opacity * (ink[c] - background[c]))) <= pixelTolerance);
}

function hasStroke(pixel, ink, background) {
    const contrast = c => Math.abs(ink[c] - background[c]);
    const channel = channels.reduce((a, b) => contrast(a) >= contrast(b) ? a : b);
    const span = ink[channel] - background[channel];
    if (span === 0)
        return false;
    const opacity = (pixel[channel] - background[channel]) / span;
    // Even a rounded fill-only pixel cannot exceed the full fill by this margin.
    return (opacity - fillOpacity) * Math.abs(span) > pixelTolerance
        && matchesBlend(pixel, ink, background, Math.min(1, opacity));
}
