package main

import (
	"flag"
	"fmt"
	"io"
	"os"
	"strings"

	"github.com/larsoyd/costume-quest-modernization-patch/engine"
)

const usage = "usage: cq-modernize locate|status|install|uninstall [--game-dir DIR] | config [--game-dir DIR] [--resolution WxH] [--refresh HZ] [--vsync on|off] [--windowed on|off] [--restore] [--options FILE]"

func run(args []string, home string) (string, error) {
	if len(args) < 1 {
		return "", fmt.Errorf("refused: %s", usage)
	}
	cmd := args[0]
	if cmd == "config" {
		return config(args[1:], home)
	}
	fs := flag.NewFlagSet(cmd, flag.ContinueOnError)
	fs.SetOutput(io.Discard)
	dir := fs.String("game-dir", "", "game folder that holds the game executable")
	if err := fs.Parse(args[1:]); err != nil {
		return "", fmt.Errorf("refused: %v, %s", err, usage)
	}
	patches, err := engine.Embedded()
	if err != nil {
		return "", err
	}
	if cmd == "locate" {
		return strings.Join(engine.Locate(patches, home), "\n"), nil
	}
	actions := map[string]func([]engine.Patch, string) (string, error){
		"status": engine.Status, "install": engine.Install, "uninstall": engine.Uninstall,
	}
	action := actions[cmd]
	if action == nil {
		return "", fmt.Errorf("refused: %s", usage)
	}
	games, err := engine.ResolveGame(patches, home, *dir)
	if err != nil {
		return "", err
	}
	var out []string
	for _, game := range games {
		msg, err := action(patches, game)
		if err != nil {
			return strings.Join(out, "\n"), fmt.Errorf("game=%q %w", game, err)
		}
		out = append(out, fmt.Sprintf("[cq-modernize] game=%q %s", game, msg))
	}
	return strings.Join(out, "\n"), nil
}

func onOff(s string, dst *bool) error {
	switch s {
	case "":
	case "on":
		*dst = true
	case "off":
		*dst = false
	default:
		return fmt.Errorf("refused: %q is not on or off", s)
	}
	return nil
}

func config(args []string, home string) (string, error) {
	fs := flag.NewFlagSet("config", flag.ContinueOnError)
	fs.SetOutput(io.Discard)
	path := fs.String("options", "", "the game's options.sav")
	dir := fs.String("game-dir", "", "game folder, to pick the settings of its build")
	res := fs.String("resolution", "", "screen size such as 3440x1440")
	refresh := fs.Int("refresh", 0, "refresh rate in Hz as the game lists it")
	vsync := fs.String("vsync", "", "on or off")
	windowed := fs.String("windowed", "", "on or off")
	restore := fs.Bool("restore", false, "put back the settings from before the first change")
	if err := fs.Parse(args); err != nil {
		return "", fmt.Errorf("refused: %v, %s", err, usage)
	}
	if *path == "" {
		*path = engine.OptionsPath(home, configGame(home, *dir))
	}
	if *restore {
		if err := engine.RestoreDisplay(*path); err != nil {
			return "", err
		}
	}
	d, err := engine.ReadDisplay(*path)
	if err != nil {
		return "", err
	}
	changed := *res != "" || *refresh != 0 || *vsync != "" || *windowed != ""
	if *res != "" {
		if d.Width, d.Height, err = engine.ParseResolution(*res); err != nil {
			return "", err
		}
	}
	if *refresh != 0 {
		d.Refresh = *refresh
	}
	if err := onOff(*vsync, &d.VSync); err != nil {
		return "", err
	}
	if err := onOff(*windowed, &d.Windowed); err != nil {
		return "", err
	}
	if changed {
		if err := engine.WriteDisplay(*path, d); err != nil {
			return "", err
		}
	}
	return fmt.Sprintf("[cq-modernize] options=%q resolution=%dx%d refresh=%d vsync=%t windowed=%t", *path, d.Width, d.Height, d.Refresh, d.VSync, d.Windowed), nil
}

// the one game found, or none when there are several and the native build is meant
func configGame(home, dir string) string {
	patches, err := engine.Embedded()
	if err != nil {
		return dir
	}
	games, err := engine.ResolveGame(patches, home, dir)
	if err != nil || len(games) != 1 {
		return dir
	}
	return games[0]
}

func main() {
	home, err := os.UserHomeDir()
	if err == nil {
		var out string
		out, err = run(os.Args[1:], home)
		if out != "" {
			fmt.Println(out)
		}
		if err == nil {
			return
		}
	}
	fmt.Fprintln(os.Stderr, "[cq-modernize]", err)
	os.Exit(1)
}
