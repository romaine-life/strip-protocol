package records

import (
	"os"
	"path/filepath"
	"runtime"
	"testing"
)

// A program beside the caller wins; one installed in its own folder is found on PATH;
// none at all says where it looked.
func TestStartFindsTheProgramBesideOrOnPath(t *testing.T) {
	ext := ""
	if runtime.GOOS == "windows" {
		ext = ".exe"
	}
	caller, other := t.TempDir(), t.TempDir()
	self := filepath.Join(caller, "tmux-strip"+ext)
	write := func(path string) {
		if err := os.WriteFile(path, []byte("x"), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	write(self)
	write(filepath.Join(other, "strip-owner"+ext))
	t.Setenv("PATH", other)

	got, err := besideOrOnPath(self, "strip-owner")
	if err != nil || got != filepath.Join(other, "strip-owner"+ext) {
		t.Fatalf("on PATH: %q %v", got, err)
	}
	write(filepath.Join(caller, "strip-owner"+ext))
	if got, err := besideOrOnPath(self, "strip-owner"); err != nil || got != filepath.Join(caller, "strip-owner"+ext) {
		t.Fatalf("beside: %q %v", got, err)
	}
	t.Setenv("PATH", t.TempDir())
	if got, err := besideOrOnPath(filepath.Join(t.TempDir(), "x"+ext), "strip-owner"); err == nil {
		t.Fatalf("found %q with nothing anywhere", got)
	}
}
