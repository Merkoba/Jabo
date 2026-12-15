# Completions for jabo.

_jabo() {
    local cur=${COMP_WORDS[COMP_CWORD]}
    local prev=${COMP_WORDS[COMP_CWORD-1]}
    local modes='region window monitor all color'
    local options='--dir --file --no-save --no-clipboard --monitor --pointer
        --wait --format --quality --name --notify --exec --shadow --no-decoration
        --last --geometry --aspect --size --font --hints --no-magnifier
        --no-snap --annotate-color --annotate-width --color-format --config --no-config --help --version'

    COMPREPLY=()

    case $prev in
        -d|--dir)
            compopt -o filenames 2>/dev/null
            COMPREPLY=($(compgen -d -- "$cur"))
            return
            ;;
        -f|--file|--config)
            compopt -o filenames 2>/dev/null
            COMPREPLY=($(compgen -f -- "$cur"))
            return
            ;;
        -m|--monitor)
            local file names=''

            for file in /sys/class/drm/card*-*/status; do
                [ "$(cat "$file" 2>/dev/null)" = connected ] || continue
                file=${file%/status}
                file=${file##*/}
                names+=" ${file#card*-}"
            done

            COMPREPLY=($(compgen -W "$names" -- "$cur"))
            return
            ;;
        --exec)
            COMPREPLY=($(compgen -c -- "$cur"))
            return
            ;;
        --format)
            COMPREPLY=($(compgen -W 'png jpg webp' -- "$cur"))
            return
            ;;
        --color-format)
            COMPREPLY=($(compgen -W 'hex rgb hsl' -- "$cur"))
            return
            ;;
        --annotate-color)
            COMPREPLY=($(compgen -W 'red orange yellow green blue purple white black' -- "$cur"))
            return
            ;;
        --aspect)
            COMPREPLY=($(compgen -W '1:1 4:3 3:2 16:9 16:10 21:9 9:16' -- "$cur"))
            return
            ;;
        -w|--wait|--quality|--name|--geometry|--size|--font|--annotate-width)
            return
            ;;
    esac

    if [[ $cur == -* ]]; then
        COMPREPLY=($(compgen -W "$options" -- "$cur"))
    else
        COMPREPLY=($(compgen -W "$modes" -- "$cur"))
    fi
}

complete -F _jabo jabo
