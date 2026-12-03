# ADR-0126: Shared icon fonts for the app and website

**Status:** Proposed

The app and the website used Font Awesome 5.15.4 for interface icons
([ADR-0015](0015-edi-app-stack.md) and
[website ADR-0014](../../../website/adrs/0014-font-awesome-icons.md)).
EasyDiffraction adds Solid, Light and Technical drawings for the reviewed
interface and scientific concepts.

Keep the three families in one SVG catalogue. A semantic name has one fixed
codepoint in all three families. Generate desktop and web fonts from those
paths. QML references such as `ed:project` use the selected app family.
An explicit family prefix chooses a fixed face. Existing inherited controls
and explicitly named Font Awesome icons can still use the separate stock
faces. The Edi fonts contain only Edi names and codepoints. Roles that use the
same artwork point to one source glyph. Each toggle state that communicates a
different action or view resolves its own icon reference.

The public site renders navigation and text icons through the same glyph map.
Zensical supplies the SVG container for layout, and its text uses a WOFF2
font. A drawing change and font rebuild do not require changes to the site
markup, stylesheet or QML references. The final review’s choices are materialized in the SVG catalogue.
