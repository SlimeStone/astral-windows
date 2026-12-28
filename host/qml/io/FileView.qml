import Astral.Private

// text() and data() follow the file: a binding that calls them runs again when
// it changes. Reading path and blockLoading first makes sure they're set even
// if this is asked before the object is complete.
FileViewBase {
    function text(): string { void path; void blockLoading; void blockAllReads; void revision; return readText(); }
    function data(): var { void path; void blockLoading; void blockAllReads; void revision; return readData(); }
}
