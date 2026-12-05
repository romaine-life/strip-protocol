package records

import (
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
)

// Find is the path of the house program name ("strip-owner", "strip"), where the
// house says it is installed, never where the caller happens to be: each app has a
// folder of its own, and a program moves between apps as it gets a release of its own
// (AHT-231), so it is first looked for in every app's current folder that at-update has
// registered (registeredDir), then on this process's PATH. The records come first
// because they are always current: a long-running process holds the PATH it started
// with, from before an app it needs was installed. On Windows name gets .exe. A role of
// the world is never found this way: RoleStart runs it from this build's ordos.exe.
func Find(name string) (string, error) { return find(name, registeredDir()) }

// registeredDir is at-update's records, one <app>.json per installed app, each with
// "path", the app's current folder: %LOCALAPPDATA%\at-update\registered on Windows.
func registeredDir() string {
	local, err := os.UserCacheDir()
	if err != nil {
		return ""
	}
	return filepath.Join(local, "at-update", "registered")
}

func find(name, registered string) (string, error) {
	file := name
	if runtime.GOOS == "windows" && filepath.Ext(file) == "" {
		file += ".exe"
	}
	if path := inRecords(file, registered); path != "" {
		return path, nil
	}
	path, err := exec.LookPath(file)
	if err == nil {
		return path, nil
	}
	return "", fmt.Errorf("%s is in no app's folder in at-update's records (%s) and not on this process's PATH: %w", file, registered, err)
}

// inRecords is file in the first registered app's folder that has it, "" when none has
// it. The app named for the program comes first: while a program moves out of a shared
// app into one of its own, both ship it for a while, and its own release is the current
// one. The rest follow by app name, the order at-update gives the apps' folders in
// AT_HOME_PATH (register.HomePathEntries). A record that doesn't read is skipped, as
// at-update's next run writes it again.
func inRecords(file, registered string) string {
	if registered == "" {
		return ""
	}
	entries, err := os.ReadDir(registered)
	if err != nil {
		return ""
	}
	var apps []string
	for _, e := range entries {
		if app, ok := strings.CutSuffix(e.Name(), ".json"); ok && !e.IsDir() {
			apps = append(apps, app)
		}
	}
	slices.Sort(apps)
	if i := slices.Index(apps, strings.TrimSuffix(file, filepath.Ext(file))); i > 0 {
		apps = append(append([]string{apps[i]}, apps[:i]...), apps[i+1:]...)
	}
	for _, app := range apps {
		b, err := os.ReadFile(filepath.Join(registered, app+".json"))
		if err != nil {
			continue
		}
		var rec struct {
			Path string `json:"path"`
		}
		if json.Unmarshal(b, &rec) != nil || rec.Path == "" {
			continue
		}
		path := filepath.Join(rec.Path, file)
		if info, err := os.Stat(path); err == nil && info.Mode().IsRegular() {
			return path
		}
	}
	return ""
}
