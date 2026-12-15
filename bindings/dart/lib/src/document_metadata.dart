/// How one document metadata field resolved when the document was opened.
enum MetadataState {
  /// The loaded native library has no metadata query; nothing was observed.
  unknown,

  /// `/Info` or the key is missing from the document.
  absent,

  /// The key is present and decodes to the empty string.
  empty,

  /// The key is present and decodes to a non-empty UTF-8 string.
  present,

  /// The key is present but unusable: wrong PDF type, embedded NUL, invalid
  /// UTF-8, or larger than the engine's per-field size limit.
  invalid,

  /// The document is encrypted and locked; metadata has not been decrypted.
  unavailable,
}

/// State of the document's `/Info` dictionary as a whole.
enum MetadataInfoState { unknown, absent, present, invalid, unavailable }

/// One metadata field and how it resolved.
final class MetadataField {
  const MetadataField._(this.state, this.value);

  const MetadataField.unknown() : this._(MetadataState.unknown, null);
  const MetadataField.absent() : this._(MetadataState.absent, null);
  const MetadataField.empty() : this._(MetadataState.empty, '');
  const MetadataField.present(String value)
    : this._(MetadataState.present, value);
  const MetadataField.invalid() : this._(MetadataState.invalid, null);
  const MetadataField.unavailable() : this._(MetadataState.unavailable, null);

  final MetadataState state;

  /// The decoded UTF-8 value for [MetadataState.present] or
  /// [MetadataState.empty]; `null` for every other state.
  final String? value;

  bool get isPresent => state == MetadataState.present;
  bool get isEmpty => state == MetadataState.empty;
  bool get isAbsent => state == MetadataState.absent;
  bool get isInvalid => state == MetadataState.invalid;
  bool get isUnavailable => state == MetadataState.unavailable;
  bool get isKnown => state != MetadataState.unknown;

  @override
  String toString() => 'MetadataField(${state.name}, $value)';
}

/// Metadata snapshot decoded from the opened document's `/Info` dictionary.
///
/// Values are UTF-8 Dart copies taken when the document was opened; they stay
/// readable after the document handle is closed. A missing field is `absent`
/// with a `null` value, an empty field is `empty` with `''`, and an
/// unreadable field is `invalid` with a `null` value. `unknown` means the
/// loaded native library could not answer at all.
final class DocumentMetadata {
  const DocumentMetadata({
    this.infoState = MetadataInfoState.unknown,
    this.title = const MetadataField.unknown(),
    this.author = const MetadataField.unknown(),
    this.subject = const MetadataField.unknown(),
    this.keywords = const MetadataField.unknown(),
    this.creator = const MetadataField.unknown(),
    this.producer = const MetadataField.unknown(),
    this.created = const MetadataField.unknown(),
    this.modified = const MetadataField.unknown(),
  });

  final MetadataInfoState infoState;
  final MetadataField title;
  final MetadataField author;
  final MetadataField subject;
  final MetadataField keywords;
  final MetadataField creator;
  final MetadataField producer;

  /// Raw `/CreationDate` string (for example `D:20261215153000+08'00'`),
  /// decoded as UTF-8. Time-zone suffixes are preserved verbatim; parsing to a
  /// `DateTime` is left to the caller.
  final MetadataField created;

  /// Raw `/ModDate` string, see [created].
  final MetadataField modified;
}
