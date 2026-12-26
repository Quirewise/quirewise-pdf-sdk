// Windows GDI backend for the reader example. Never use a default printer.
import 'dart:ffi';
import 'dart:io';
import 'dart:math' as math;

import 'package:ffi/ffi.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';

const _queue = 'Microsoft Print to PDF';
final _system = "${Platform.environment['SystemRoot']}\\System32";
final _gdi = DynamicLibrary.open('$_system\\gdi32.dll');
final _spool = DynamicLibrary.open('$_system\\winspool.drv');
final _kernel = DynamicLibrary.open('$_system\\kernel32.dll');

void requireLocalPath(String path) {
  if (!RegExp(r'^[A-Za-z]:\\').hasMatch(path) ||
      path.substring(2).contains(':')) {
    throw ArgumentError('Choose a local output directory');
  }
  final driveType = _kernel
      .lookupFunction<
        Uint32 Function(Pointer<Utf16>),
        int Function(Pointer<Utf16>)
      >('GetDriveTypeW');
  final type = using(
    (arena) => driveType(path.substring(0, 3).toNativeUtf16(allocator: arena)),
  );
  if (type != 3) throw ArgumentError('Choose a local fixed drive');
}

// MoveFileW never replaces an existing file. The temporary job and the
// destination are on the same volume, so no partial copy is published.
void publishPdf(String source, String destination) {
  final move = _kernel
      .lookupFunction<
        Int32 Function(Pointer<Utf16>, Pointer<Utf16>),
        int Function(Pointer<Utf16>, Pointer<Utf16>)
      >('MoveFileW');
  final moved = using(
    (arena) => move(
      source.toNativeUtf16(allocator: arena),
      destination.toNativeUtf16(allocator: arena),
    ),
  );
  if (moved == 0) {
    throw FileSystemException('Cannot publish printed PDF', destination);
  }
}

typedef _Handle = Pointer<Void>;
typedef _DcCall = Int32 Function(_Handle);
typedef _DocCall = int Function(_Handle);

final class _DocInfo extends Struct {
  @Int32()
  external int size;
  external Pointer<Utf16> name;
  external Pointer<Utf16> output;
  external Pointer<Utf16> dataType;
  @Uint32()
  external int flags;
}

// The first five fields of PRINTER_INFO_2W. GetPrinterW allocates no memory;
// the entire buffer, including driver strings, is owned by the caller.
final class _PrinterInfo extends Struct {
  external Pointer<Utf16> server;
  external Pointer<Utf16> name;
  external Pointer<Utf16> share;
  external Pointer<Utf16> port;
  external Pointer<Utf16> driver;
}

void _verifyPrinter(Arena arena, Pointer<Utf16> name) {
  final open = _spool
      .lookupFunction<
        Int32 Function(Pointer<Utf16>, Pointer<_Handle>, _Handle),
        int Function(Pointer<Utf16>, Pointer<_Handle>, _Handle)
      >('OpenPrinterW');
  final get = _spool
      .lookupFunction<
        Int32 Function(
          _Handle,
          Uint32,
          Pointer<Uint8>,
          Uint32,
          Pointer<Uint32>,
        ),
        int Function(_Handle, int, Pointer<Uint8>, int, Pointer<Uint32>)
      >('GetPrinterW');
  final close = _spool.lookupFunction<_DcCall, _DocCall>('ClosePrinter');
  final handle = arena<_Handle>();
  if (open(name, handle, nullptr) == 0) {
    throw StateError('$_queue is unavailable');
  }
  try {
    final size = arena<Uint32>();
    get(handle.value, 2, nullptr, 0, size);
    if (size.value < sizeOf<_PrinterInfo>()) {
      throw StateError('Cannot read the PDF queue configuration');
    }
    final buffer = arena<Uint8>(size.value);
    if (get(handle.value, 2, buffer, size.value, size) == 0) {
      throw StateError('Cannot verify the PDF queue configuration');
    }
    final queue = buffer.cast<_PrinterInfo>().ref;
    if (queue.server != nullptr ||
        queue.name == nullptr ||
        queue.name.toDartString() != _queue ||
        queue.port == nullptr ||
        queue.port.toDartString() != 'PORTPROMPT:' ||
        queue.driver == nullptr ||
        queue.driver.toDartString().toLowerCase() != _queue.toLowerCase()) {
      throw StateError('Expected the local Microsoft PDF driver');
    }
  } finally {
    close(handle.value);
  }
}

int submitPrintJob(
  Arena arena,
  RasterImage image,
  int dpi,
  String output, {
  required bool fit,
}) {
  final name = _queue.toNativeUtf16(allocator: arena);
  _verifyPrinter(arena, name);
  final create = _gdi
      .lookupFunction<
        _Handle Function(
          Pointer<Utf16>,
          Pointer<Utf16>,
          Pointer<Utf16>,
          _Handle,
        ),
        _Handle Function(
          Pointer<Utf16>,
          Pointer<Utf16>,
          Pointer<Utf16>,
          _Handle,
        )
      >('CreateDCW');
  final delete = _gdi.lookupFunction<_DcCall, _DocCall>('DeleteDC');
  final dc = create(
    'WINSPOOL'.toNativeUtf16(allocator: arena),
    name,
    nullptr,
    nullptr,
  );
  if (dc == nullptr) throw StateError('CreateDCW failed');
  try {
    final caps = _gdi
        .lookupFunction<
          Int32 Function(_Handle, Int32),
          int Function(_Handle, int)
        >('GetDeviceCaps');
    final width = caps(dc, 8); // HORZRES
    final height = caps(dc, 10); // VERTRES
    final dpiX = caps(dc, 88); // LOGPIXELSX
    final dpiY = caps(dc, 90); // LOGPIXELSY
    if (width <= 0 || height <= 0 || dpiX <= 0 || dpiY <= 0) {
      throw StateError('The queue reported invalid paper dimensions');
    }
    final xPixels = image.width * dpiX / dpi;
    final yPixels = image.height * dpiY / dpi;
    final scale = math.min(1.0, math.min(width / xPixels, height / yPixels));
    if (scale < 1 && !fit) {
      throw StateError('The page does not fit at the requested print size');
    }
    final w = (xPixels * scale).ceil().clamp(1, width);
    final h = (yPixels * scale).ceil().clamp(1, height);
    final info = arena<_DocInfo>();
    info.ref
      ..size = sizeOf<_DocInfo>()
      ..name = 'Quirewise page'.toNativeUtf16(allocator: arena)
      ..output = output.toNativeUtf16(allocator: arena);
    final start = _gdi
        .lookupFunction<
          Int32 Function(_Handle, Pointer<_DocInfo>),
          int Function(_Handle, Pointer<_DocInfo>)
        >('StartDocW');
    final startPage = _gdi.lookupFunction<_DcCall, _DocCall>('StartPage');
    final endPage = _gdi.lookupFunction<_DcCall, _DocCall>('EndPage');
    final finish = _gdi.lookupFunction<_DcCall, _DocCall>('EndDoc');
    final abort = _gdi.lookupFunction<_DcCall, _DocCall>('AbortDoc');
    final job = start(dc, info);
    if (job <= 0) throw StateError('StartDocW failed');
    try {
      if (startPage(dc) <= 0) throw StateError('StartPage failed');
      _draw(arena, dc, image, (width - w) ~/ 2, (height - h) ~/ 2, w, h);
      if (endPage(dc) <= 0) throw StateError('EndPage failed');
      if (finish(dc) <= 0) throw StateError('EndDoc failed');
      return job;
    } catch (_) {
      abort(dc);
      rethrow;
    }
  } finally {
    delete(dc);
  }
}

void _draw(
  Arena arena,
  _Handle dc,
  RasterImage image,
  int x,
  int y,
  int w,
  int h,
) {
  final stretch = _gdi
      .lookupFunction<
        Int32 Function(
          _Handle,
          Int32,
          Int32,
          Int32,
          Int32,
          Int32,
          Int32,
          Int32,
          Int32,
          Pointer<Uint8>,
          Pointer<Int32>,
          Uint32,
          Uint32,
        ),
        int Function(
          _Handle,
          int,
          int,
          int,
          int,
          int,
          int,
          int,
          int,
          Pointer<Uint8>,
          Pointer<Int32>,
          int,
          int,
        )
      >('StretchDIBits');
  // BITMAPINFOHEADER, top-down BI_RGB with one plane and 32 bits per pixel.
  final header = arena<Int32>(10);
  header[0] = 40;
  header[1] = image.width;
  header[2] = -image.height;
  header[3] = (32 << 16) | 1;
  final bits = arena<Uint8>(image.bytes);
  final target = bits.asTypedList(image.bytes);
  final source = image.pixels;
  for (var i = 0; i < image.bytes; i += 4) {
    final alpha = source[i + 3];
    // Convert straight RGBA to BGRX, compositing transparency over white.
    for (var c = 0; c < 3; c++) {
      target[i + c] = 255 - ((255 - source[i + 2 - c]) * alpha + 127) ~/ 255;
    }
  }
  const srcCopy = 0x00cc0020;
  final rows = stretch(
    dc,
    x,
    y,
    w,
    h,
    0,
    0,
    image.width,
    image.height,
    bits,
    header,
    0,
    srcCopy,
  );
  if (rows == 0 || rows == -1) throw StateError('StretchDIBits failed');
}
