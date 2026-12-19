// Initialises the ABI 3 layout gate (`struct_size`, `abi_version`, `reserved`)
// of every structure the binding passes across the ABI. Callers allocate the
// structure with `calloc`, which zeroes `reserved`, `reserved2` and payload
// fields before the gate is written.
import 'dart:ffi';

import 'ffi_types.dart';

void gatePageInfo(Pointer<QwvPageInfo> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvPageInfo>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateSecurityInfo(Pointer<QwvSecurityInfo> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvSecurityInfo>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateMetadataInfo(Pointer<QwvMetadataInfo> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvMetadataInfo>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateViewPreferences(Pointer<QwvViewPreferences> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvViewPreferences>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateContentFlags(Pointer<QwvPageContentFlags> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvPageContentFlags>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gatePageAnalysis(Pointer<QwvPageAnalysis> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvPageAnalysis>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateTextInfo(Pointer<QwvTextInfo> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextInfo>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateTextLine(Pointer<QwvTextLine> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextLine>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateTextCluster(Pointer<QwvTextCluster> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextCluster>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateImageInfo(Pointer<QwvImageInfo> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvImageInfo>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateSearchResult(Pointer<QwvTextSearchResult> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextSearchResult>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateTextHit(Pointer<QwvTextHit> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextHit>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateTextMapping(Pointer<QwvTextMapping> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvTextMapping>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}

void gateRasterRequest(Pointer<QwvRasterRequest> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvRasterRequest>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
  ref.reserved2 = 0;
}

void gateRasterReport(Pointer<QwvRasterReport> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvRasterReport>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
  ref.reserved2 = 0;
  ref.reserved3 = 0;
}

void gateFontOptions(Pointer<QwvFontOptions> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvFontOptions>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
  ref.reserved2 = 0;
}

void gateOpenOptions(Pointer<QwvOpenOptions> pointer) {
  final ref = pointer.ref;
  ref.structSize = sizeOf<QwvOpenOptions>();
  ref.abiVersion = qwvAbiVersion;
  ref.reserved = 0;
}
