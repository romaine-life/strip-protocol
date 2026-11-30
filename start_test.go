package records

import (
	"encoding/json"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

// Find takes a program from the app at-update's records say ships it, whichever app that
// is now, then from PATH, and says where it looked when neither has it.
func TestFindTakesTheProgramFromTheRecordsThenPath(t *testing.T) {
	exe := ""
	if runtime.GOOS == "windows" {
		exe = ".exe"
	}
	write := func(path, body string) {
		t.Helper()
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(body), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	// record writes registered\<app>.json naming folder as the app's current folder.
	record := func(registered, app, folder string) {
		t.Helper()
		b := `{"app": "` + app + `", "repo": "romaine-life/` + app + `", "tag": "v1", "path": ` + quoteJSON(folder) + `}`
		write(filepath.Join(registered, app+".json"), b)
	}
	type layout struct {
		registered, toolsApp, ownApp, onPath string
	}
	cases := []struct {
		name  string
		setup func(l layout)
		want  func(l layout) string // "" wants an error
	}{
		{"in at-home-tools' record", func(l layout) {
			record(l.registered, "at-home-tools", l.toolsApp)
			write(filepath.Join(l.toolsApp, "strip-owner"+exe), "x")
			record(l.registered, "pull-request", t.TempDir())
		}, func(l layout) string { return filepath.Join(l.toolsApp, "strip-owner"+exe) }},
		{"in its own app's record", func(l layout) {
			record(l.registered, "at-home-tools", l.toolsApp)
			write(filepath.Join(l.toolsApp, "tmux-strip"+exe), "x")
			record(l.registered, "strip-owner", l.ownApp)
			write(filepath.Join(l.ownApp, "strip-owner"+exe), "x")
		}, func(l layout) string { return filepath.Join(l.ownApp, "strip-owner"+exe) }},
		{"its own app wins while at-home-tools still ships it too", func(l layout) {
			record(l.registered, "at-home-tools", l.toolsApp)
			write(filepath.Join(l.toolsApp, "strip-owner"+exe), "x")
			record(l.registered, "strip-owner", l.ownApp)
			write(filepath.Join(l.ownApp, "strip-owner"+exe), "x")
		}, func(l layout) string { return filepath.Join(l.ownApp, "strip-owner"+exe) }},
		{"a record wins over a PATH from before the install", func(l layout) {
			record(l.registered, "strip-owner", l.ownApp)
			write(filepath.Join(l.ownApp, "strip-owner"+exe), "x")
			write(filepath.Join(l.onPath, "strip-owner"+exe), "x")
		}, func(l layout) string { return filepath.Join(l.ownApp, "strip-owner"+exe) }},
		{"no record has it, PATH does", func(l layout) {
			record(l.registered, "at-home-tools", l.toolsApp)
			write(filepath.Join(l.registered, "broken.json"), "{")
			write(filepath.Join(l.onPath, "strip-owner"+exe), "x")
		}, func(l layout) string { return filepath.Join(l.onPath, "strip-owner"+exe) }},
		{"no records at all, PATH has it", func(l layout) {
			os.Remove(l.registered)
			write(filepath.Join(l.onPath, "strip-owner"+exe), "x")
		}, func(l layout) string { return filepath.Join(l.onPath, "strip-owner"+exe) }},
		{"found nowhere", func(l layout) {
			record(l.registered, "at-home-tools", l.toolsApp)
			write(filepath.Join(l.toolsApp, "tmux-strip"+exe), "x")
		}, func(layout) string { return "" }},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			l := layout{filepath.Join(t.TempDir(), "registered"), t.TempDir(), t.TempDir(), t.TempDir()}
			if err := os.MkdirAll(l.registered, 0o755); err != nil {
				t.Fatal(err)
			}
			t.Setenv("PATH", l.onPath)
			c.setup(l)
			got, err := find("strip-owner", l.registered)
			want := c.want(l)
			if want == "" {
				if err == nil {
					t.Fatalf("found %q with it nowhere", got)
				}
				if !strings.Contains(err.Error(), l.registered) || !strings.Contains(err.Error(), "PATH") {
					t.Fatalf("the error names neither place it looked: %v", err)
				}
				return
			}
			if err != nil || !strings.EqualFold(got, want) {
				t.Fatalf("got %q %v, want %q", got, err, want)
			}
		})
	}
}

func quoteJSON(s string) string {
	b, _ := json.Marshal(s)
	return string(b)
}
