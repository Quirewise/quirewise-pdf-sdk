/// PDF documents, text snapshots, selections, search, reading order, font
/// policy, page analysis and raster images through the Quirewise shared
/// library ABI 3 (`qwv`).
///
/// The binding targets ABI 3 only. Load a matching `quirewise.dll`
/// (Windows x64) or `libquirewise.so` (Linux x64) and set `QUIREWISE_DLL` or
/// pass the path to [QuirewiseNative.load]; a library reporting another ABI is
/// rejected explicitly and is never used as a fallback.
library;

export 'src/constants.dart';
export 'src/document.dart' show OpenOptions, QuirewiseDocument;
export 'src/models.dart';
export 'src/native.dart'
    show
        QuirewiseException,
        QuirewiseIncompatibleLibraryException,
        QuirewiseLayoutMismatchException,
        QuirewiseLibraryLoadException,
        QuirewiseLibraryMissingException,
        QuirewiseNative,
        QuirewiseReducedQualityPrintException,
        QuirewiseStatusException,
        QuirewiseSymbolMissingException;
export 'src/offsets.dart';
export 'src/png.dart' show encodeRgbaPng;
export 'src/raster.dart' show RasterImage, RasterOperation, RasterRequest;
export 'src/sha256.dart' show sha256Hex;
export 'src/text.dart'
    show
        TextCluster,
        TextHit,
        TextInfo,
        TextLine,
        TextMapping,
        TextSearchResult,
        TextSelection,
        TextSnapshot;
export 'src/view_edit.dart'
    show
        ViewEditDocument,
        ViewEditDrawInfo,
        ViewEditGeometry,
        ViewEditLibraryException,
        ViewEditNative,
        ViewEditScanApplyInfo,
        ViewEditScanDetection,
        ViewEditScanPreview,
        ViewEditScanQuadInfo,
        ViewEditStatusException,
        ViewEditSymbolMissingException;
