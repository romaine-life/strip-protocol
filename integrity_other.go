//go:build !windows

package records

// Elsewhere the socket's folder (0700) is the only gate, and every peer is the user's own.

func ownLevel() Level { return LevelMedium }
