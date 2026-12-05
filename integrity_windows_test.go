//go:build windows

package records

import (
	"context"
	"errors"
	"os"
	"os/exec"
	"strings"
	"syscall"
	"testing"
	"unsafe"

	at "forgejo.romaine.life/ordos/language/gen/go"
	"golang.org/x/sys/windows"
)

// lowHelper names the scenario a copy of this test binary runs at Low integrity
// (TestLowHelper), as a Claude session's tools run.
const lowHelper = "RECORDS_LOW_HELPER"

// runLow runs scenario in a copy of this test binary at Low integrity, with state as its
// XDG_STATE_HOME, and returns what it printed; the scenario failing fails the test.
func runLow(t *testing.T, scenario, state string) string {
	t.Helper()
	var own windows.Token
	if err := windows.OpenProcessToken(windows.CurrentProcess(),
		windows.TOKEN_DUPLICATE|windows.TOKEN_QUERY|windows.TOKEN_ADJUST_DEFAULT|windows.TOKEN_ASSIGN_PRIMARY, &own); err != nil {
		t.Fatal(err)
	}
	defer own.Close()
	var low windows.Token
	if err := windows.DuplicateTokenEx(own, 0, nil, windows.SecurityImpersonation, windows.TokenPrimary, &low); err != nil {
		t.Fatal(err)
	}
	defer low.Close()
	sid, err := windows.CreateWellKnownSid(windows.WinLowLabelSid)
	if err != nil {
		t.Fatal(err)
	}
	label := windows.Tokenmandatorylabel{Label: windows.SIDAndAttributes{Sid: sid, Attributes: windows.SE_GROUP_INTEGRITY}}
	if err := windows.SetTokenInformation(low, windows.TokenIntegrityLevel, (*byte)(unsafe.Pointer(&label)), label.Size()); err != nil {
		t.Fatal(err)
	}
	cmd := exec.Command(os.Args[0], "-test.run=^TestLowHelper$", "-test.v")
	cmd.Env = append(os.Environ(), lowHelper+"="+scenario, "XDG_STATE_HOME="+state)
	cmd.SysProcAttr = &syscall.SysProcAttr{Token: syscall.Token(low), HideWindow: true, CreationFlags: windows.CREATE_NO_WINDOW}
	out, err := cmd.CombinedOutput()
	if err != nil {
		t.Fatalf("the Low helper's %s failed: %v\n%s", scenario, err, out)
	}
	return string(out)
}

// TestLowHelper is the Low side of the tests below, run only by runLow.
func TestLowHelper(t *testing.T) {
	scenario := os.Getenv(lowHelper)
	if scenario == "" {
		t.Skip("run at Low integrity by runLow")
	}
	if got := OwnLevel(); got >= LevelMedium {
		t.Fatalf("the helper runs at %#x, not Low", got)
	}
	switch scenario {
	case "no-owner":
		// No world is reached: a Low process can't open the world's pipe, and this test
		// binary is in no world's folder, so it has no at-claude host to ask either.
		ownerWorld = namedWorld("strip-protocol-test-no-world")
		started := false
		startOwner = func(context.Context, *at.World) (*at.RoleInstance, error) {
			started = true
			return nil, errors.New("not started")
		}
		err := Call("changed", nil, nil)
		if started {
			t.Fatal("a Low process started strip-owner")
		}
		if err == nil || !strings.Contains(err.Error(), "no at-claude host") {
			t.Fatalf("a Low process finding no owner and no host said %v", err)
		}
		t.Log("low caller: no owner started")
	default:
		t.Fatalf("no scenario %q", scenario)
	}
}

// A Low process that finds no owner, and has no at-claude host to wait for it, says so at
// once and starts none; one at Medium or above has the world start one.
func TestOnlyMediumStartsTheOwner(t *testing.T) {
	base, err := os.MkdirTemp("", "lo")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(base) })
	runLow(t, "no-owner", base)
	if OwnLevel() < LevelMedium {
		return
	}
	t.Setenv("XDG_STATE_HOME", base)
	fakeOwnerWorld(t, nil)
	started := false
	start := startOwner
	t.Cleanup(func() { startOwner = start })
	startOwner = func(context.Context, *at.World) (*at.RoleInstance, error) {
		started = true
		return nil, errors.New("not started")
	}
	if err := Call("changed", nil, nil); err == nil {
		t.Fatal("no owner answered, yet the call worked")
	}
	if !started {
		t.Fatal("a Medium process finding no owner didn't start one")
	}
}
