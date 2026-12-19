// Tiny RGBA image helpers for the reader: view rotation, selection highlight
// projection and an on-image marker. No external packages are used.
import 'dart:typed_data';

import 'package:quirewise_pdf/quirewise_pdf.dart';

/// A view rotation applied on top of the rendered page bitmap.
///
/// The native mapping maps page user space to display space using the page's
/// intrinsic `/Rotate`, and to device space using the requested scale. This
/// frame adds a reader-controlled clockwise rotation (0/90/180/270) of the
/// device bitmap. [deviceToScreen] and [screenToDevice] are exact inverses.
class ViewFrame {
  ViewFrame({
    required this.deviceWidth,
    required this.deviceHeight,
    int rotation = 0,
  }) : rotation = ((rotation % 360) + 360) % 360 {
    if (this.rotation != 0 &&
        this.rotation != 90 &&
        this.rotation != 180 &&
        this.rotation != 270) {
      throw ArgumentError.value(
        rotation,
        'rotation',
        'must be 0, 90, 180 or 270',
      );
    }
  }

  final int deviceWidth;
  final int deviceHeight;

  /// Clockwise view rotation in degrees.
  final int rotation;

  int get screenWidth =>
      rotation == 90 || rotation == 270 ? deviceHeight : deviceWidth;
  int get screenHeight =>
      rotation == 90 || rotation == 270 ? deviceWidth : deviceHeight;

  /// Maps a continuous device-space coordinate to screen space.
  (double, double) deviceToScreen(double x, double y) {
    switch (rotation) {
      case 90:
        return (deviceHeight - y, x);
      case 180:
        return (deviceWidth - x, deviceHeight - y);
      case 270:
        return (y, deviceWidth - x);
      default:
        return (x, y);
    }
  }

  /// Maps a continuous screen-space coordinate back to device space.
  (double, double) screenToDevice(double x, double y) {
    switch (rotation) {
      case 90:
        return (y, deviceHeight - x);
      case 180:
        return (deviceWidth - x, deviceHeight - y);
      case 270:
        return (deviceWidth - y, x);
      default:
        return (x, y);
    }
  }
}

/// Rotates top-down RGBA8 pixels clockwise by [degrees] (0/90/180/270).
///
/// Returns a newly allocated buffer and its dimensions. The rotation matches
/// [ViewFrame]: a device pixel `(x, y)` moves to the screen pixel at
/// [ViewFrame.deviceToScreen] of its centre.
({Uint8List pixels, int width, int height}) rotateRgbaPixels(
  Uint8List pixels,
  int width,
  int height,
  int degrees,
) {
  final rotation = ((degrees % 360) + 360) % 360;
  if (pixels.length != width * height * 4) {
    throw ArgumentError(
      'RGBA buffer has ${pixels.length} bytes, expected '
      '${width * height * 4}',
    );
  }
  if (rotation == 0) {
    return (pixels: Uint8List.fromList(pixels), width: width, height: height);
  }
  final outWidth = rotation == 90 || rotation == 270 ? height : width;
  final outHeight = rotation == 90 || rotation == 270 ? width : height;
  final out = Uint8List(outWidth * outHeight * 4);
  for (var y = 0; y < height; y++) {
    for (var x = 0; x < width; x++) {
      final int nx;
      final int ny;
      switch (rotation) {
        case 90:
          nx = height - 1 - y;
          ny = x;
        case 180:
          nx = width - 1 - x;
          ny = height - 1 - y;
        case 270:
          nx = y;
          ny = width - 1 - x;
        default:
          nx = x;
          ny = y;
      }
      final src = (y * width + x) * 4;
      final dst = (ny * outWidth + nx) * 4;
      out[dst] = pixels[src];
      out[dst + 1] = pixels[src + 1];
      out[dst + 2] = pixels[src + 2];
      out[dst + 3] = pixels[src + 3];
    }
  }
  return (pixels: out, width: outWidth, height: outHeight);
}

/// Screen-space polygon of [quads] mapped from page user space.
List<List<(double, double)>> projectQuads(
  TextMapping mapping,
  ViewFrame frame,
  List<PdfQuad> quads,
) {
  final result = <List<(double, double)>>[];
  for (final quad in quads) {
    final device = mapping.quad(TextSpace.user, quad, TextSpace.device);
    final polygon = <(double, double)>[];
    for (final corner in device.corners) {
      polygon.add(frame.deviceToScreen(corner.$1, corner.$2));
    }
    result.add(polygon);
  }
  return result;
}

/// Fills convex or concave [polygons] (even-odd scanline) into RGBA8 pixels.
///
/// Pixels whose centres fall inside a polygon are alpha-blended with
/// `(r, g, b)`. Returns the number of pixel writes; alpha stays 255.
int fillPolygons(
  Uint8List pixels,
  int width,
  int height,
  List<List<(double, double)>> polygons, {
  required int r,
  required int g,
  required int b,
  double alpha = 0.38,
}) {
  var writes = 0;
  for (final polygon in polygons) {
    if (polygon.length < 3) continue;
    var minY = double.infinity;
    var maxY = double.negativeInfinity;
    for (final point in polygon) {
      if (point.$2 < minY) minY = point.$2;
      if (point.$2 > maxY) maxY = point.$2;
    }
    final yStart = minY.floor().clamp(0, height);
    final yEnd = maxY.ceil().clamp(0, height);
    for (var y = yStart; y < yEnd; y++) {
      final scanY = y + 0.5;
      final crossings = <double>[];
      for (var i = 0; i < polygon.length; i++) {
        final a = polygon[i];
        final c = polygon[(i + 1) % polygon.length];
        final ay = a.$2;
        final cy = c.$2;
        if ((ay <= scanY && cy > scanY) || (cy <= scanY && ay > scanY)) {
          final t = (scanY - ay) / (cy - ay);
          crossings.add(a.$1 + t * (c.$1 - a.$1));
        }
      }
      crossings.sort();
      for (var i = 0; i + 1 < crossings.length; i += 2) {
        final xStart = crossings[i].floor().clamp(0, width);
        final xEnd = crossings[i + 1].ceil().clamp(0, width);
        for (var x = xStart; x < xEnd; x++) {
          final offset = (y * width + x) * 4;
          pixels[offset] = (pixels[offset] * (1 - alpha) + r * alpha).round();
          pixels[offset + 1] = (pixels[offset + 1] * (1 - alpha) + g * alpha)
              .round();
          pixels[offset + 2] = (pixels[offset + 2] * (1 - alpha) + b * alpha)
              .round();
          pixels[offset + 3] = 255;
          writes += 1;
        }
      }
    }
  }
  return writes;
}

/// Draws a small cross marker centred at continuous screen coordinate
/// `(cx, cy)`.
int drawCross(
  Uint8List pixels,
  int width,
  int height,
  double cx,
  double cy, {
  int radius = 6,
  int r = 220,
  int g = 30,
  int b = 30,
}) {
  final px = cx.floor();
  final py = cy.floor();
  var writes = 0;
  for (var dy = -radius; dy <= radius; dy++) {
    for (var dx = -radius; dx <= radius; dx++) {
      final onCross = dx.abs() <= 1 || dy.abs() <= 1;
      if (!onCross) continue;
      final x = px + dx;
      final y = py + dy;
      if (x < 0 || y < 0 || x >= width || y >= height) continue;
      final offset = (y * width + x) * 4;
      pixels[offset] = r;
      pixels[offset + 1] = g;
      pixels[offset + 2] = b;
      pixels[offset + 3] = 255;
      writes += 1;
    }
  }
  return writes;
}

/// Counts pixels whose RGBA value differs between [a] and [b].
int countChangedPixels(Uint8List a, Uint8List b) {
  if (a.length != b.length) {
    throw ArgumentError('pixel buffers differ in length');
  }
  var changed = 0;
  for (var i = 0; i < a.length; i += 4) {
    if (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2]) {
      changed += 1;
    }
  }
  return changed;
}
