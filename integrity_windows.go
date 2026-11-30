//go:build windows

package records

import (
	"errors"
	"fmt"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

// tokenLevel is a token's integrity level, its mandatory label's RID.
func tokenLevel(t windows.Token) (Level, error) {
	var n uint32
	err := windows.GetTokenInformation(t, windows.TokenIntegrityLevel, nil, 0, &n)
	if !errors.Is(err, windows.ERROR_INSUFFICIENT_BUFFER) {
		return 0, fmt.Errorf("reading the token's integrity level: %w", err)
	}
	b := make([]byte, n)
	if err := windows.GetTokenInformation(t, windows.TokenIntegrityLevel, &b[0], n, &n); err != nil {
		return 0, fmt.Errorf("reading the token's integrity level: %w", err)
	}
	sid := (*windows.Tokenmandatorylabel)(unsafe.Pointer(&b[0])).Label.Sid
	count := sid.SubAuthorityCount()
	if count == 0 {
		return 0, errors.New("the token's integrity label has no level")
	}
	return Level(sid.SubAuthority(uint32(count) - 1)), nil
}

// ownLevel is this process's integrity level; one it can't read counts as Low.
func ownLevel() Level {
	level, err := tokenLevel(windows.GetCurrentProcessToken())
	if err != nil {
		return LevelLow
	}
	return level
}

// Process is a process held open: while it is, its id can't pass to another process, so
// what is read of it and done to it by id is about the same one.
type Process struct {
	Pid int
	h   windows.Handle
}

// OpenProcess holds process pid open to read it; Close lets it go.
func OpenProcess(pid int) (*Process, error) {
	if pid <= 0 {
		return nil, fmt.Errorf("no process %d", pid)
	}
	h, err := windows.OpenProcess(windows.PROCESS_QUERY_LIMITED_INFORMATION, false, uint32(pid))
	if err != nil {
		return nil, fmt.Errorf("opening process %d: %w", pid, err)
	}
	return &Process{pid, h}, nil
}

func (p *Process) Close() { windows.CloseHandle(p.h) }

// Created is when the process started.
func (p *Process) Created() (time.Time, error) {
	var created, exited, kernel, user windows.Filetime
	if err := windows.GetProcessTimes(p.h, &created, &exited, &kernel, &user); err != nil {
		return time.Time{}, fmt.Errorf("reading process %d's start: %w", p.Pid, err)
	}
	return time.Unix(0, created.Nanoseconds()), nil
}

// Image is the full path of the program the process runs.
func (p *Process) Image() (string, error) {
	buf := make([]uint16, windows.MAX_LONG_PATH)
	n := uint32(len(buf))
	if err := windows.QueryFullProcessImageName(p.h, 0, &buf[0], &n); err != nil {
		return "", fmt.Errorf("reading process %d's program: %w", p.Pid, err)
	}
	return windows.UTF16ToString(buf[:n]), nil
}

// Parent is the id of the process that started this one.
func (p *Process) Parent() (int, error) {
	var info windows.PROCESS_BASIC_INFORMATION
	if err := windows.NtQueryInformationProcess(p.h, windows.ProcessBasicInformation, unsafe.Pointer(&info), uint32(unsafe.Sizeof(info)), nil); err != nil {
		return 0, fmt.Errorf("reading process %d's parent: %w", p.Pid, err)
	}
	return int(info.InheritedFromUniqueProcessId), nil
}

// Level is the process's integrity level, for whom it may ask; one that can't be read is
// Low.
func (p *Process) Level() Level {
	level, err := p.ReadLevel()
	if err != nil {
		return LevelLow
	}
	return level
}

// ReadLevel is the process's integrity level, or why it can't be read, for what must not
// act on a process it can't place.
func (p *Process) ReadLevel() (Level, error) {
	var t windows.Token
	if err := windows.OpenProcessToken(p.h, windows.TOKEN_QUERY, &t); err != nil {
		return 0, fmt.Errorf("opening process %d's token: %w", p.Pid, err)
	}
	defer t.Close()
	return tokenLevel(t)
}
