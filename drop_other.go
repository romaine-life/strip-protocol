//go:build !windows

package records

import "syscall"

// droppedErrno is nothing past dropped's own errnos outside Windows.
func droppedErrno(syscall.Errno) bool { return false }
