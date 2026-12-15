# Completions for jabo.

function __jabo_monitors
    for file in /sys/class/drm/card*-*/status
        if test (cat $file 2>/dev/null) = connected
            string replace -r '^.*/card\d+-([^/]+)/status$' '$1' $file
        end
    end
end

function __jabo_needs_mode
    not __fish_seen_subcommand_from region window monitor all color
end

complete -c jabo -f

complete -c jabo -n __jabo_needs_mode -a region -d 'Select a rectangle on a frozen screen'
complete -c jabo -n __jabo_needs_mode -a window -d 'The active window'
complete -c jabo -n __jabo_needs_mode -a monitor -d 'The active monitor'
complete -c jabo -n __jabo_needs_mode -a all -d 'Every monitor in one image'
complete -c jabo -n __jabo_needs_mode -a color -d 'Pick the colour of a pixel'

complete -c jabo -s d -l dir -x -a '(__fish_complete_directories)' -d 'Save into this folder'
complete -c jabo -s f -l file -r -F -d 'Save to exactly this file, or - for standard output'
complete -c jabo -s n -l no-save -d 'Do not write a file'
complete -c jabo -s c -l no-clipboard -d 'Do not copy to the clipboard'
complete -c jabo -s m -l monitor -x -a '(__jabo_monitors)' -d 'Monitor to capture'
complete -c jabo -s p -l pointer -d 'Include the mouse pointer'
complete -c jabo -s w -l wait -x -d 'Seconds to wait before capturing'
complete -c jabo -l format -x -a 'png jpg webp' -d 'File format'
complete -c jabo -l quality -x -d 'jpg and webp quality, 1 to 100'
complete -c jabo -l name -x -d 'File name as a strftime pattern'
complete -c jabo -l notify -d 'Show a notification after a capture too'
complete -c jabo -l exec -x -a '(__fish_complete_command)' -d 'Run this command with the saved file'
complete -c jabo -l shadow -d "Window mode: include the window's shadow"
complete -c jabo -l no-decoration -d 'Window mode: leave out title bar and borders'
complete -c jabo -l last -d 'Region mode: capture the last region again'
complete -c jabo -l geometry -x -d 'Region mode: capture X,Y,WxH without asking'
complete -c jabo -l aspect -x -a '1:1 4:3 3:2 16:9 16:10 21:9 9:16' -d 'Region mode: keep this shape'
complete -c jabo -l size -x -a '1920x1080 1280x720 800x600 512x512' -d 'Region mode: exactly this size'
complete -c jabo -l font -x -d 'Region mode: font of the overlay'
complete -c jabo -l hints -d 'Region mode: show the controls'
complete -c jabo -l no-magnifier -d 'Region mode: no close-up next to the pointer'
complete -c jabo -l no-snap -d 'Region mode: a click does not select a window'
complete -c jabo -l annotate-color -x -a 'red orange yellow green blue purple white black' -d 'Region mode: colour the arrow and the pencil start with'
complete -c jabo -l annotate-width -x -d 'Region mode: how wide the arrow and the pencil draw'
complete -c jabo -l color-format -x -a 'hex rgb hsl' -d 'Color mode: how the colour is written'
complete -c jabo -l config -r -F -d 'Read the defaults from this file'
complete -c jabo -l no-config -d 'Do not read a configuration file'
complete -c jabo -s h -l help -d 'Show the help'
complete -c jabo -s V -l version -d 'Show the version'
