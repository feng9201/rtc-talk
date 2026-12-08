# Pinyin engine

Controlled copy of the AOSP 2009 Apache-2.0 pinyin engine from the user-referenced nvrgui/src/googlelib. Original source headers and Qt file IO adaptation are retained unchanged, with per-file SHA256 provenance in manifest.json. The small Qt visibility shim is retained for that interface. This is external engine code, not copied business UI or a reference-project build artifact.

The client owns its keyboard UI and input lifecycle. No MainWindow/Setting/Keyboard.ui, credentials, dictionaries or private log-cpp sources are copied. The system dictionary is read from the configured existing file (default /system/font/dict/dict_pinyin.dat); mutable user state is isolated in a private temporary directory and removed at exit. Persistent personalization is not implemented.
