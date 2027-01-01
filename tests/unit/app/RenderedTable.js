.pragma library

function descendants(root) {
    const result = [];
    const visit = item => {
        result.push(item);
        for (const child of item.children || []) visit(child);
    };
    if (root) visit(root);
    return result;
}
function cells(root) {
    for (const item of descendants(root)) {
        const row = (item.children || []).filter(child => typeof child.horizontalAlignment === "number");
        if (row.length >= 2) return row;
    }
    return [];
}
function texts(root) {
    return descendants(root).filter(item => item.visible && item.width > 0 && item.height > 0 &&
        typeof item.text === "string" && item.text !== "" && item.font && item.color);
}
function borderLines(root) {
    return descendants(root).filter(item => item.visible && item.height > 0 && item.height <= 2 &&
        item.width >= root.width * 0.8 && item.color && String(item.color) !== "#00000000");
}

function series(root) {
    const found = [];
    for (const item of descendants(root))
        if (item.seriesList !== undefined)
            for (let index = 0; index < item.seriesList.length; ++index)
                if (!found.includes(item.seriesList[index])) found.push(item.seriesList[index]);
    return found;
}

function clippedBounds(item, viewport, box) {
    const bounds = {
        left: Math.max(0, box.x), top: Math.max(0, box.y),
        right: Math.min(viewport.width, box.x + box.width),
        bottom: Math.min(viewport.height, box.y + box.height),
        shown: true
    };
    for (let ancestor = item; ancestor; ancestor = ancestor.parent) {
        bounds.shown = bounds.shown && ancestor.visible && ancestor.opacity > 0;
        if (ancestor.clip) {
            const clip = ancestor.mapToItem(viewport, 0, 0, ancestor.width, ancestor.height);
            bounds.left = Math.max(bounds.left, clip.x);
            bounds.top = Math.max(bounds.top, clip.y);
            bounds.right = Math.min(bounds.right, clip.x + clip.width);
            bounds.bottom = Math.min(bounds.bottom, clip.y + clip.height);
        }
    }
    return bounds;
}

function glyphInk(item, viewport, metrics, text, fitElision = false) {
    if (!item || item.width <= 0 || item.height <= 0 || !text)
        return null;
    metrics.font = item.font;
    const padding = item.leftPadding ?? 0;
    const room = item.width - padding - (item.rightPadding ?? 0);
    if (fitElision && item.truncated && item.elide !== Qt.ElideNone)
        text = metrics.elidedText(text, item.elide, room);
    const glyphs = metrics.tightBoundingRect(text);
    if (glyphs.width <= 0 || glyphs.height <= 0)
        return null;
    const spare = room - metrics.advanceWidth(text);
    const alignment = item.effectiveHorizontalAlignment ?? item.horizontalAlignment;
    const inset = alignment === Qt.AlignRight ? spare : alignment === Qt.AlignHCenter ? spare / 2 : 0;
    const natural = item.mapToItem(viewport, padding + inset + glyphs.x,
        item.baselineOffset + glyphs.y, glyphs.width, glyphs.height);
    const visible = clippedBounds(item, viewport, natural);
    const paints = visible.shown && item.color.a > 0
        && visible.right > visible.left && visible.bottom > visible.top;
    return {natural, visible, paints};
}

function wholeInk(ink, tolerance = 0.6) {
    if (!ink || !ink.paints)
        return false;
    const {natural, visible} = ink;
    return visible.left <= natural.x + tolerance && visible.top <= natural.y + tolerance
        && visible.right >= natural.x + natural.width - tolerance
        && visible.bottom >= natural.y + natural.height - tolerance;
}
