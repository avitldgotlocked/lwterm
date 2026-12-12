-- A practical lwterm config. Copy it to ~/.config/lwterm/lwterm.lua and tweak.
-- Every option is listed with its default in docs/lwterm.lua.
-- The file is Lua: it can branch on environment variables, keep themes in
-- separate files, and bind keys to functions. Saving it reloads the config live.

local home = os.getenv("HOME")
local on_laptop = os.getenv("HOSTNAME") == "laptop" -- example of per-machine tweaks

-- A colour theme as a plain table (you could also `require "themes.mytheme"`,
-- which loads ~/.config/lwterm/themes/mytheme.lua).
local theme = {
  foreground = "#c0caf5",
  background = "#1a1b26",
  normal = { "#15161e", "#f7768e", "#9ece6a", "#e0af68", "#7aa2f7", "#bb9af7", "#7dcfff", "#a9b1d6" },
  bright = { "#414868", "#f7768e", "#9ece6a", "#e0af68", "#7aa2f7", "#bb9af7", "#7dcfff", "#c0caf5" },
  cursor = { cursor = "#c0caf5", text = "#1a1b26" },
  selection = { background = "#33467c", foreground = "none" },
  search = { background = "#e0af68", foreground = "#1a1b26", focused = "#ff9e64" },
  bar = { background = "#7aa2f7", foreground = "#1a1b26" },
}

return {
  font = {
    -- "monospace" is your system's default monospace font. To use a specific one,
    -- put its name here (see `fc-list :spacing=mono family`), e.g. "JetBrains Mono".
    -- A font that isn't installed falls back to "monospace" with a warning.
    family = "monospace",
    size = on_laptop and 12 or 11,
    ligatures = true,          -- only has an effect with fonts that have ligatures
    offset = { x = 0, y = 2 }, -- a little extra line spacing
  },

  window = {
    padding = { x = 8, y = 6 },
    dimensions = { columns = 120, lines = 34 },
    opacity = 0.96,
    dynamic_title = true,
  },

  scrollback = { lines = 50000, multiplier = 3 },

  colors = theme,

  cursor = { style = "beam", blink = true, blink_timeout = 10 },

  shell = { program = os.getenv("SHELL") or "/bin/bash", args = { "-l" } },
  working_directory = home,
  env = { COLORTERM = "truecolor" },

  mouse = { hide_when_typing = true },
  selection = { save_to_clipboard = true },
  bell = { visual = true, duration = 100, urgent = true },
  osc52 = "copy",              -- let remote programs (tmux, nvim over ssh) set the clipboard

  keys = {
    -- New window in the same directory
    { key = "Return", mods = "Ctrl|Shift", action = "SpawnNewInstance" },
    -- Send a string: Alt+L lists the directory
    { key = "L", mods = "Alt", chars = "ls -lah\r" },
    -- Lua callback: search the web for the current selection
    { key = "S", mods = "Ctrl|Shift", fn = function(t)
        local sel = t:selection()
        if sel and #sel > 0 then
          local q = sel:gsub("[^%w]", function(c) return string.format("%%%02X", string.byte(c)) end)
          t:spawn("xdg-open 'https://duckduckgo.com/?q=" .. q .. "'")
        end
      end },
    -- Lua callback: toggle between two font sizes
    { key = "F12", fn = function(t)
        t:set_font_size(t:get_font_size() > 14 and 11 or 18)
      end },
    -- Unbind a default (Ctrl+Shift+K = ClearHistory) so the key reaches the program
    { key = "K", mods = "Ctrl|Shift", action = "None" },
  },
}
