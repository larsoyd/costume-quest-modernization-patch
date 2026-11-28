package main

import (
	"flag"
	"fmt"
	"io"
	"os"
	"strings"

	"github.com/larsoyd/costume-quest-widescreen-fix/engine"
)

const usage = "usage: cq-widescreen locate|status|install|uninstall [--game-dir DIR]"

func run(args []string, home string) (string, error) {
	if len(args) < 1 {
		return "", fmt.Errorf("refused: %s", usage)
	}
	cmd := args[0]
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
		out = append(out, fmt.Sprintf("[cq-widescreen] game=%q %s", game, msg))
	}
	return strings.Join(out, "\n"), nil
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
	fmt.Fprintln(os.Stderr, "[cq-widescreen]", err)
	os.Exit(1)
}
