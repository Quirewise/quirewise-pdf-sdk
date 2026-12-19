// Native and Dart function-pointer signatures used by `native.dart`.
// Kept separate so the loader and the direct ABI surface stay readable.
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'ffi_types.dart';

// ---------------------------------------------------------------------------
// Native/Dart function signatures.

typedef AbiVersionN = Int32 Function();
typedef AbiVersionD = int Function();
typedef AbiCheckN = Int32 Function(Uint32);
typedef AbiCheckD = int Function(int);
typedef VersionStringN = Pointer<Utf8> Function();
typedef VersionStringD = Pointer<Utf8> Function();
typedef StatusNameN = Pointer<Utf8> Function(Int32);
typedef StatusNameD = Pointer<Utf8> Function(int);
typedef CapabilitiesN = Uint32 Function();
typedef CapabilitiesD = int Function();
typedef FontOptionsInitN = Void Function(Pointer<QwvFontOptions>);
typedef FontOptionsInitD = void Function(Pointer<QwvFontOptions>);
typedef OpenOptionsInitN = Void Function(Pointer<QwvOpenOptions>);
typedef OpenOptionsInitD = void Function(Pointer<QwvOpenOptions>);
typedef OpenN =
    Int32 Function(
      Pointer<Utf8>,
      Pointer<QwvOpenOptions>,
      Pointer<Pointer<Void>>,
    );
typedef OpenD =
    int Function(
      Pointer<Utf8>,
      Pointer<QwvOpenOptions>,
      Pointer<Pointer<Void>>,
    );
typedef CloseN = Void Function(Pointer<Void>);
typedef CloseD = void Function(Pointer<Void>);
typedef VoidToSizeN = Size Function(Pointer<Void>);
typedef VoidToSizeD = int Function(Pointer<Void>);
typedef UnlockN = Int32 Function(Pointer<Void>, Pointer<Utf8>);
typedef UnlockD = int Function(Pointer<Void>, Pointer<Utf8>);
typedef LockStateN = Int32 Function(Pointer<Void>);
typedef LockStateD = int Function(Pointer<Void>);
typedef SetFontOptionsN =
    Int32 Function(Pointer<Void>, Pointer<QwvFontOptions>);
typedef SetFontOptionsD = int Function(Pointer<Void>, Pointer<QwvFontOptions>);
typedef FontOptionsN = Int32 Function(Pointer<Void>, Pointer<QwvFontOptions>);
typedef FontOptionsD = int Function(Pointer<Void>, Pointer<QwvFontOptions>);
typedef RefreshFontsN = Int32 Function(Pointer<Void>);
typedef RefreshFontsD = int Function(Pointer<Void>);
typedef FontDiagnosticsN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<Pointer<QwvFontDiagnostic>>,
      Pointer<UintPtr>,
    );
typedef FontDiagnosticsD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<Pointer<QwvFontDiagnostic>>,
      Pointer<UintPtr>,
    );
typedef FontDiagnosticsFreeN = Void Function(Pointer<QwvFontDiagnostic>, Size);
typedef FontDiagnosticsFreeD = void Function(Pointer<QwvFontDiagnostic>, int);
typedef SecurityInfoN = Int32 Function(Pointer<Void>, Pointer<QwvSecurityInfo>);
typedef SecurityInfoD = int Function(Pointer<Void>, Pointer<QwvSecurityInfo>);
typedef MetadataInfoN = Int32 Function(Pointer<Void>, Pointer<QwvMetadataInfo>);
typedef MetadataInfoD = int Function(Pointer<Void>, Pointer<QwvMetadataInfo>);
typedef MetadataFreeN = Void Function(Pointer<QwvMetadataInfo>);
typedef MetadataFreeD = void Function(Pointer<QwvMetadataInfo>);
typedef PageCountN = Int32 Function(Pointer<Void>, Pointer<UintPtr>);
typedef PageCountD = int Function(Pointer<Void>, Pointer<UintPtr>);
typedef PageGeometryN =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvPageInfo>);
typedef PageGeometryD = int Function(Pointer<Void>, int, Pointer<QwvPageInfo>);
typedef ViewPreferencesN =
    Int32 Function(Pointer<Void>, Pointer<QwvViewPreferences>);
typedef ViewPreferencesD =
    int Function(Pointer<Void>, Pointer<QwvViewPreferences>);
typedef PageLabelsN =
    Int32 Function(
      Pointer<Void>,
      Pointer<Pointer<QwvPageLabelRange>>,
      Pointer<UintPtr>,
    );
typedef PageLabelsD =
    int Function(
      Pointer<Void>,
      Pointer<Pointer<QwvPageLabelRange>>,
      Pointer<UintPtr>,
    );
typedef FreeLabelRangeN = Void Function(Pointer<QwvPageLabelRange>, Size);
typedef FreeLabelRangeD = void Function(Pointer<QwvPageLabelRange>, int);
typedef ContentFlagsN =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvPageContentFlags>);
typedef ContentFlagsD =
    int Function(Pointer<Void>, int, Pointer<QwvPageContentFlags>);
typedef OutlineN =
    Int32 Function(
      Pointer<Void>,
      Pointer<Pointer<QwvOutlineEntry>>,
      Pointer<UintPtr>,
    );
typedef OutlineD =
    int Function(
      Pointer<Void>,
      Pointer<Pointer<QwvOutlineEntry>>,
      Pointer<UintPtr>,
    );
typedef FreeOutlineN = Void Function(Pointer<QwvOutlineEntry>, Size);
typedef FreeOutlineD = void Function(Pointer<QwvOutlineEntry>, int);
typedef PageAnalysisN =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvPageAnalysis>);
typedef PageAnalysisD =
    int Function(Pointer<Void>, int, Pointer<QwvPageAnalysis>);
typedef SnapshotOpenN =
    Int32 Function(Pointer<Void>, Size, Uint32, Pointer<Pointer<Void>>);
typedef SnapshotOpenD =
    int Function(Pointer<Void>, int, int, Pointer<Pointer<Void>>);
typedef TextInfoN = Int32 Function(Pointer<Void>, Pointer<QwvTextInfo>);
typedef TextInfoD = int Function(Pointer<Void>, Pointer<QwvTextInfo>);
typedef CountFromSnapN = Size Function(Pointer<Void>);
typedef CountFromSnapD = int Function(Pointer<Void>);
typedef TextLineN = Int32 Function(Pointer<Void>, Size, Pointer<QwvTextLine>);
typedef TextLineD = int Function(Pointer<Void>, int, Pointer<QwvTextLine>);
typedef TextClusterN =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvTextCluster>);
typedef TextClusterD =
    int Function(Pointer<Void>, int, Pointer<QwvTextCluster>);
typedef ClusterLineN = Size Function(Pointer<Void>, Uint32);
typedef ClusterLineD = int Function(Pointer<Void>, int);
typedef LineClusterN = Uint32 Function(Pointer<Void>, Size, Size);
typedef LineClusterD = int Function(Pointer<Void>, int, int);
typedef TextImageN = Int32 Function(Pointer<Void>, Size, Pointer<QwvImageInfo>);
typedef TextImageD = int Function(Pointer<Void>, int, Pointer<QwvImageInfo>);
typedef TextDiagnosticN =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvDiagnostic>);
typedef TextDiagnosticD =
    int Function(Pointer<Void>, int, Pointer<QwvDiagnostic>);
typedef TextPtrN = Pointer<Utf8> Function(Pointer<Void>, Pointer<UintPtr>);
typedef TextPtrD = Pointer<Utf8> Function(Pointer<Void>, Pointer<UintPtr>);
typedef SizeFromSnapN = Size Function(Pointer<Void>);
typedef SizeFromSnapD = int Function(Pointer<Void>);
typedef SnapSizeToSizeN = Int32 Function(Pointer<Void>, Size, Pointer<UintPtr>);
typedef SnapSizeToSizeD = int Function(Pointer<Void>, int, Pointer<UintPtr>);
typedef ClusterRangeN =
    Int32 Function(Pointer<Void>, Uint32, Pointer<UintPtr>, Pointer<UintPtr>);
typedef ClusterRangeD =
    int Function(Pointer<Void>, int, Pointer<UintPtr>, Pointer<UintPtr>);
typedef ClusterQuadN = Int32 Function(Pointer<Void>, Uint32, Pointer<QwvQuad>);
typedef ClusterQuadD = int Function(Pointer<Void>, int, Pointer<QwvQuad>);
typedef UnitSpanN =
    Int32 Function(Pointer<Void>, Size, Pointer<UintPtr>, Pointer<UintPtr>);
typedef UnitSpanD =
    int Function(Pointer<Void>, int, Pointer<UintPtr>, Pointer<UintPtr>);
typedef RangeToRangeN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Size,
      Pointer<UintPtr>,
      Pointer<UintPtr>,
    );
typedef RangeToRangeD =
    int Function(Pointer<Void>, int, int, Pointer<UintPtr>, Pointer<UintPtr>);
typedef SearchN =
    Int32 Function(
      Pointer<Void>,
      Pointer<Utf8>,
      Size,
      Pointer<QwvTextSearchResult>,
    );
typedef SearchD =
    int Function(
      Pointer<Void>,
      Pointer<Utf8>,
      int,
      Pointer<QwvTextSearchResult>,
    );
typedef HitTestN =
    Int32 Function(Pointer<Void>, Double, Double, Pointer<QwvTextHit>);
typedef HitTestD =
    int Function(Pointer<Void>, double, double, Pointer<QwvTextHit>);
typedef Select2N =
    Int32 Function(Pointer<Void>, Size, Size, Pointer<Pointer<Void>>);
typedef Select2D =
    int Function(Pointer<Void>, int, int, Pointer<Pointer<Void>>);
typedef SelectPointsN =
    Int32 Function(
      Pointer<Void>,
      Double,
      Double,
      Double,
      Double,
      Pointer<Pointer<Void>>,
    );
typedef SelectPointsD =
    int Function(
      Pointer<Void>,
      double,
      double,
      double,
      double,
      Pointer<Pointer<Void>>,
    );
typedef SelectionClusterN =
    Int32 Function(Pointer<Void>, Size, Pointer<Uint32>);
typedef SelectionClusterD = int Function(Pointer<Void>, int, Pointer<Uint32>);
typedef SelectionQuadN = Int32 Function(Pointer<Void>, Size, Pointer<QwvQuad>);
typedef SelectionQuadD = int Function(Pointer<Void>, int, Pointer<QwvQuad>);
typedef ReversedN = Int32 Function(Pointer<Void>);
typedef ReversedD = int Function(Pointer<Void>);
typedef MappingInitN =
    Int32 Function(
      Pointer<QwvPageInfo>,
      Pointer<QwvRect>,
      Double,
      Int32,
      Int32,
      Pointer<QwvTextMapping>,
    );
typedef MappingInitD =
    int Function(
      Pointer<QwvPageInfo>,
      Pointer<QwvRect>,
      double,
      int,
      int,
      Pointer<QwvTextMapping>,
    );
typedef MappingPointN =
    Int32 Function(
      Pointer<QwvTextMapping>,
      Int32,
      Double,
      Double,
      Int32,
      Pointer<Double>,
      Pointer<Double>,
    );
typedef MappingPointD =
    int Function(
      Pointer<QwvTextMapping>,
      int,
      double,
      double,
      int,
      Pointer<Double>,
      Pointer<Double>,
    );
typedef MappingQuadN =
    Int32 Function(
      Pointer<QwvTextMapping>,
      Int32,
      Pointer<QwvQuad>,
      Int32,
      Pointer<QwvQuad>,
    );
typedef MappingQuadD =
    int Function(
      Pointer<QwvTextMapping>,
      int,
      Pointer<QwvQuad>,
      int,
      Pointer<QwvQuad>,
    );
typedef DeviceCenterN =
    Int32 Function(
      Pointer<QwvTextMapping>,
      Int32,
      Int32,
      Pointer<Double>,
      Pointer<Double>,
    );
typedef DeviceCenterD =
    int Function(
      Pointer<QwvTextMapping>,
      int,
      int,
      Pointer<Double>,
      Pointer<Double>,
    );
typedef HitSpaceN =
    Int32 Function(
      Pointer<Void>,
      Pointer<QwvTextMapping>,
      Int32,
      Double,
      Double,
      Pointer<QwvTextHit>,
    );
typedef HitSpaceD =
    int Function(
      Pointer<Void>,
      Pointer<QwvTextMapping>,
      int,
      double,
      double,
      Pointer<QwvTextHit>,
    );
typedef SelectSpaceN =
    Int32 Function(
      Pointer<Void>,
      Pointer<QwvTextMapping>,
      Int32,
      Double,
      Double,
      Double,
      Double,
      Pointer<Pointer<Void>>,
    );
typedef SelectSpaceD =
    int Function(
      Pointer<Void>,
      Pointer<QwvTextMapping>,
      int,
      double,
      double,
      double,
      double,
      Pointer<Pointer<Void>>,
    );
typedef RasterN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<QwvRasterRequest>,
      Pointer<QwvRasterReport>,
    );
typedef RasterD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<QwvRasterRequest>,
      Pointer<QwvRasterReport>,
    );
typedef RasterFreeN = Void Function(Pointer<QwvRasterReport>);
typedef RasterFreeD = void Function(Pointer<QwvRasterReport>);
typedef OpOpenN = Int32 Function(Pointer<Uint64>);
typedef OpOpenD = int Function(Pointer<Uint64>);
typedef OpCancelN = Int32 Function(Uint64);
typedef OpCancelD = int Function(int);
typedef OpStateN = Int32 Function(Uint64, Pointer<Int32>, Pointer<Int32>);
typedef OpStateD = int Function(int, Pointer<Int32>, Pointer<Int32>);
typedef OpReleaseN = Int32 Function(Uint64);
typedef OpReleaseD = int Function(int);
