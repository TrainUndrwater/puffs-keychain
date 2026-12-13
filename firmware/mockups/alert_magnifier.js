// Host-side preview of a watch-type alert card: the old binoculars and the new magnifier, drawn
// with the same geometry as watch.c alert_icon (22 px box, 2 px strokes), at 2x. Not a device dump.
ObjC.import('AppKit');
function run(argv) {
  const out = argv[0], S = 2, W = 470 * S, H = 300 * S;
  const bmp = $.NSBitmapImageRep.alloc.initWithBitmapDataPlanesPixelsWidePixelsHighBitsPerSampleSamplesPerPixelHasAlphaIsPlanarColorSpaceNameBytesPerRowBitsPerPixel(null, W, H, 8, 4, true, false, $.NSDeviceRGBColorSpace, 0, 0);
  $.NSGraphicsContext.saveGraphicsState;
  $.NSGraphicsContext.setCurrentContext($.NSGraphicsContext.graphicsContextWithBitmapImageRep(bmp));
  const hex = (v, a) => $.NSColor.colorWithCalibratedRedGreenBlueAlpha(((v >> 16) & 255) / 255, ((v >> 8) & 255) / 255, (v & 255) / 255, a === undefined ? 1 : a);
  hex(0x000000).setFill; $.NSRectFill($.NSMakeRect(0, 0, W, H));
  const Y = (y, h) => H - (y + h) * S;   // top-left coordinates (as LVGL) to AppKit's bottom-left
  function rrect(x, y, w, h, r, fill, strokeCol) {
    const p = $.NSBezierPath.bezierPathWithRoundedRectXRadiusYRadius($.NSMakeRect(x * S, Y(y, h), w * S, h * S), r * S, r * S);
    if (fill !== null) { hex(fill).setFill; p.fill; }
    if (strokeCol !== undefined) { p.lineWidth = 2 * S; hex(strokeCol).setStroke; p.stroke; }
  }
  function ring(x, y, w, h, col) {   // LVGL's 2 px border sits inside the box
    const p = $.NSBezierPath.bezierPathWithOvalInRect($.NSMakeRect((x + 1) * S, Y(y + 1, h - 2), (w - 2) * S, (h - 2) * S));
    p.lineWidth = 2 * S; hex(col).setStroke; p.stroke;
  }
  function box(x, y, w, h, col) { hex(col).setFill; $.NSRectFill($.NSMakeRect(x * S, Y(y, h), w * S, h * S)); }
  function line(x1, y1, x2, y2, wd, col) {
    const p = $.NSBezierPath.bezierPath; p.moveToPoint($.NSMakePoint(x1 * S, H - y1 * S)); p.lineToPoint($.NSMakePoint(x2 * S, H - y2 * S));
    p.lineWidth = wd * S; p.lineCapStyle = 1; hex(col).setStroke; p.stroke;
  }
  function text(s, x, y, size, weight, col) {
    const a = $.NSMutableDictionary.alloc.init;
    a.setObjectForKey($.NSFont.systemFontOfSizeWeight(size * S, weight), $.NSFontAttributeName);
    a.setObjectForKey(hex(col), $.NSForegroundColorAttributeName);
    $(s).drawAtPointWithAttributes($.NSMakePoint(x * S, H - (y + size * 1.25) * S), a);
  }
  const V = 0xC08CFF;
  function card(y0, label, icon) {
    text(label, 24, y0 - 26, 14, 0.2, 0x8E8E93);
    rrect(24, y0, 422, 104, 22, 0x2C2C2E);
    icon(44, y0 + 18);                                      // the 22 px line icon, header row
    text('Watching', 76, y0 + 18, 17, 0.3, 0xA8A8AD);
    text('2:14 PM', 370, y0 + 18, 15, 0, 0xA8A8AD);
    text('The price of the flight to Lisbon', 44, y0 + 50, 20, 0, 0xF2F2F2);
    text('dropped below $600.', 44, y0 + 74, 20, 0, 0xF2F2F2);
  }
  card(40, 'Before: binoculars', (x, y) => {
    for (let k = 0; k < 2; k++) ring(x + (k ? 12 : 0), y + 9, 10, 10, V);
    box(x + 9, y + 12, 4, 2, V);
    for (let k = 0; k < 2; k++) box(x + (k ? 16 : 4), y + 3, 2, 7, V);
  });
  card(180, 'After: magnifier (watch.c, this build)', (x, y) => {
    ring(x + 1, y + 1, 15, 15, V);
    line(x + 14, y + 14, x + 20, y + 20, 3, V);
  });
  $.NSGraphicsContext.restoreGraphicsState;
  bmp.representationUsingTypeProperties($.NSBitmapImageFileTypePNG, $()).writeToFileAtomically(out, true);
}
