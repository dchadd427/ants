#!/bin/sh
# Runs a command (the web server) and keeps the log that it writes in the folder of its logs for 14 days, then deletes it. nginx writes its access log and the error log of its requests into one file there
# (docker/nginx.conf), and both name the visitor's address; the Legal page says that they are deleted after 14 days. Docker's own log of a container can be cut by size only (docs/BUILD_AND_RUN.md "The web server's
# logs"), never by age, so the image does it, the way a log is always rotated: every 10 minutes the live file is renamed to a file of its own and the command is told to open a new one (SIGUSR1: nginx reopens its log
# files), and the renamed files whose last line is more than 14 days old are deleted. A line is deleted between 14 days and 14 days and 25 minutes after it was written, never before; a container that is made new (a
# deploy) takes its files with it.
#
# The command writes to the files itself, with nothing between it and them (no pipe: a reader that is slow or gone would hold up the web server at its next line), and it is the command that this script becomes
# (exec: the process keeps this script's number, so that it is the container's first process and gets the signal that stops the container). What the cutting does can fail without any harm to it.
#
#   sh ants-web-log.sh COMMAND [ARGUMENT...]
#
# ANTS_LOG_DIR (/var/log/ants), ANTS_LOG_TICK (600 seconds) and ANTS_LOG_MAX_BYTES (67108864 = 64 MiB) are overridable for tests; the number of days is not a setting.
# Optional runtime nginx overrides (strictly validated before rendering into a writable runtime dir so read_only containers work cleanly):
#   ANTS_DNS_RESOLVER        (default: 127.0.0.11)   IPv4, [IPv6], or RFC 1123 hostname (with optional :port)
#   ANTS_SERVER_HOST         (default: ants-server)  IPv4, [IPv6], or RFC 1123 hostname (no port)
#   ANTS_HUB_HOST            (default: ants-hub)     IPv4, [IPv6], or RFC 1123 hostname (no port)
#   ANTS_ASSET_ORIGIN        (default: empty)        http(s)://host[:port] CDN/asset host for hashed /assets/<sha8>/ game payload
#   ANTS_ASSET_ALLOW_ORIGIN  (default: empty)        optional extra http(s)://host[:port] site origin allowlisted for hashed asset CORS
#   ANTS_SERVER_SHARDS       (default: empty)        optional comma-separated id=host[:ws_port[:replay_port]] map for /ws/<shard> routing
set -u
umask 077
KEEP_DAYS=14
DIR=${ANTS_LOG_DIR:-/var/log/ants}
TICK=${ANTS_LOG_TICK:-600}
MAX_BYTES=${ANTS_LOG_MAX_BYTES:-67108864}
live="$DIR/web.log"
command_pid=$$

NL='
'

is_valid_ipv4() {
    case "$1" in
        ''|*[!0-9.]*|.*|*.|*..*) return 1 ;;
    esac
    old_ifs=$IFS
    IFS=.
    set -f
    set -- $1
    set +f
    IFS=$old_ifs
    [ $# -eq 4 ] || return 1
    for octet in "$@"; do
        case "$octet" in
            ''|*[!0-9]*|0[0-9]*) return 1 ;;
        esac
        [ "${#octet}" -le 3 ] || return 1
        [ "$octet" -le 255 ] || return 1
    done
    return 0
}

is_valid_port() {
    case "$1" in
        ''|*[!0-9]*|0*) return 1 ;;
    esac
    [ "${#1}" -le 5 ] || return 1
    [ "$1" -ge 1 ] && [ "$1" -le 65535 ]
}

is_valid_ipv6_bracketed() {
    case "$1" in
        '['*']') ;;
        *) return 1 ;;
    esac
    inner=${1#\[}
    inner=${inner%\]}
    case "$inner" in
        ''|*[!0-9A-Fa-f:]*|*:::*) return 1 ;;
        *:*) ;;
        *) return 1 ;;
    esac
    [ "${#inner}" -ge 2 ] && [ "${#inner}" -le 39 ] || return 1
    case "$inner" in
        :[!:]*|*[!:]:|*::*::*) return 1 ;;
    esac
    rest=$inner
    groups=0
    has_double=0
    case "$inner" in *::*) has_double=1 ;; esac
    while :; do
        case "$rest" in
            *:*)
                part=${rest%%:*}
                rest=${rest#*:}
                ;;
            *)
                part=$rest
                rest=
                ;;
        esac
        if [ -n "$part" ]; then
            [ "${#part}" -le 4 ] || return 1
            groups=$((groups + 1))
        fi
        [ -n "$rest" ] || break
    done
    if [ "$has_double" -eq 1 ]; then
        [ "$groups" -le 7 ] || return 1
    else
        [ "$groups" -eq 8 ] || return 1
    fi
    return 0
}

is_valid_hostname() {
    case "$1" in
        ''|*[!A-Za-z0-9.-]*|.*|*.|*..*) return 1 ;;
    esac
    [ "${#1}" -le 253 ] || return 1
    case "$1" in
        *[!0-9.]*) ;;
        *) is_valid_ipv4 "$1"; return $? ;;
    esac
    old_ifs=$IFS
    IFS=.
    set -f
    set -- $1
    set +f
    IFS=$old_ifs
    for label in "$@"; do
        case "$label" in
            ''|-*|*-|*[!A-Za-z0-9-]*) return 1 ;;
        esac
        [ "${#label}" -le 63 ] || return 1
    done
    return 0
}

validate_host() {
    case "$1" in
        '['*) is_valid_ipv6_bracketed "$1"; return $? ;;
        ''|*"$NL"*|*[!A-Za-z0-9.:-]*) return 1 ;;
        *:*) return 1 ;;
        *) is_valid_hostname "$1"; return $? ;;
    esac
}

validate_resolver() {
    case "$1" in
        '['*']:'*)
            host_part=${1%:*}
            port_part=${1##*:}
            is_valid_ipv6_bracketed "$host_part" && is_valid_port "$port_part"
            return $?
            ;;
        '['*)
            is_valid_ipv6_bracketed "$1"
            return $?
            ;;
        ''|*"$NL"*|*[!A-Za-z0-9.:-]*) return 1 ;;
        *:*)
            host_part=${1%%:*}
            port_part=${1#*:}
            case "$port_part" in *:*) return 1 ;; esac
            is_valid_hostname "$host_part" && is_valid_port "$port_part"
            return $?
            ;;
        *)
            is_valid_hostname "$1"
            return $?
            ;;
    esac
}

validate_origin() {
    case "$1" in
        ''|*"$NL"*) return 1 ;;
        http://*) origin_rest=${1#http://} ;;
        https://*) origin_rest=${1#https://} ;;
        *) return 1 ;;
    esac
    case "$origin_rest" in
        '['*) validate_resolver "$origin_rest"; return $? ;;
        ''|*/*|*\?*|*#*|*@*|*[!A-Za-z0-9.:-]*) return 1 ;;
    esac
    validate_resolver "$origin_rest"
}

is_valid_shard_id() {
    case "$1" in
        ''|*[!a-z0-9_-]*) return 1 ;;
    esac
    [ "${#1}" -ge 1 ] && [ "${#1}" -le 32 ]
}

# Validates ANTS_SERVER_SHARDS and writes nginx map lines ("/ws/<id>" "<host>:<ws_port>";) to $2 if $2 is non-empty.
parse_server_shards() {
    raw_shards=$1
    out_file=$2
    shard_count=0
    seen_ids=" "
    if [ -n "$out_file" ]; then
        : > "$out_file" || return 1
    fi
    old_ifs=$IFS
    IFS=,
    set -f
    set -- $raw_shards
    set +f
    IFS=$old_ifs
    for entry in "$@"; do
        trimmed=$(printf '%s' "$entry" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
        [ -n "$trimmed" ] || return 1
        case "$trimmed" in
            *=*) ;;
            *) return 1 ;;
        esac
        sid=$(printf '%s' "${trimmed%%=*}" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
        target=$(printf '%s' "${trimmed#*=}" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
        is_valid_shard_id "$sid" || return 1
        case "$seen_ids" in
            *" $sid "*) return 1 ;;
        esac
        seen_ids="${seen_ids}${sid} "
        shard_count=$((shard_count + 1))
        [ "$shard_count" -le 64 ] || return 1
        shost=
        sport_rest=
        case "$target" in
            '['*']'*)
                shost="${target%%\]*}]"
                sport_rest="${target#*\]}"
                ;;
            *)
                shost="${target%%:*}"
                if [ "$shost" != "$target" ]; then
                    sport_rest=":${target#*:}"
                fi
                ;;
        esac
        validate_host "$shost" || return 1
        ws_port=4002
        if [ -n "$sport_rest" ]; then
            case "$sport_rest" in
                :*) sport_rest="${sport_rest#:}" ;;
                *) return 1 ;;
            esac
            case "$sport_rest" in
                *:*:*) return 1 ;;
                *:*)
                    ws_port="${sport_rest%%:*}"
                    rep_port="${sport_rest#*:}"
                    is_valid_port "$ws_port" || return 1
                    is_valid_port "$rep_port" || return 1
                    ;;
                *)
                    ws_port="$sport_rest"
                    is_valid_port "$ws_port" || return 1
                    ;;
            esac
        fi
        if [ -n "$out_file" ]; then
            printf '    "/ws/%s" "%s:%s";\n' "$sid" "$shost" "$ws_port" >> "$out_file" || return 1
        fi
    done
    [ "$shard_count" -ge 1 ]
}

DNS_RESOLVER=${ANTS_DNS_RESOLVER:-}
SERVER_HOST=${ANTS_SERVER_HOST:-}
HUB_HOST=${ANTS_HUB_HOST:-}
ASSET_ORIGIN=${ANTS_ASSET_ORIGIN:-}
ASSET_ALLOW_ORIGIN=${ANTS_ASSET_ALLOW_ORIGIN:-}
SERVER_SHARDS=${ANTS_SERVER_SHARDS:-}

if [ -n "$DNS_RESOLVER" ] && ! validate_resolver "$DNS_RESOLVER"; then
    echo "web-log.sh: invalid ANTS_DNS_RESOLVER" >&2
    exit 1
fi
if [ -n "$SERVER_HOST" ] && ! validate_host "$SERVER_HOST"; then
    echo "web-log.sh: invalid ANTS_SERVER_HOST" >&2
    exit 1
fi
if [ -n "$HUB_HOST" ] && ! validate_host "$HUB_HOST"; then
    echo "web-log.sh: invalid ANTS_HUB_HOST" >&2
    exit 1
fi
if [ -n "$ASSET_ORIGIN" ] && ! validate_origin "$ASSET_ORIGIN"; then
    echo "web-log.sh: invalid ANTS_ASSET_ORIGIN" >&2
    exit 1
fi
if [ -n "$ASSET_ALLOW_ORIGIN" ] && ! validate_origin "$ASSET_ALLOW_ORIGIN"; then
    echo "web-log.sh: invalid ANTS_ASSET_ALLOW_ORIGIN" >&2
    exit 1
fi
if [ -n "$SERVER_SHARDS" ] && ! parse_server_shards "$SERVER_SHARDS" ""; then
    echo "web-log.sh: invalid ANTS_SERVER_SHARDS" >&2
    exit 1
fi

DNS_RESOLVER=${DNS_RESOLVER:-127.0.0.11}
SERVER_HOST=${SERVER_HOST:-ants-server}
HUB_HOST=${HUB_HOST:-ants-hub}

NGINX_MAIN_CONF=${ANTS_NGINX_MAIN_CONF:-/etc/nginx/nginx.conf}
NGINX_SITE_CONF=${ANTS_NGINX_SITE_CONF:-/etc/nginx/conf.d/default.conf}
NGINX_RUNTIME_DIR=${ANTS_NGINX_RUNTIME_DIR:-/tmp/ants-nginx}
HTML_DIR=${ANTS_HTML_DIR:-/usr/share/nginx/html}

if [ "$DNS_RESOLVER" != "127.0.0.11" ] || [ "$SERVER_HOST" != "ants-server" ] || [ "$HUB_HOST" != "ants-hub" ] || [ -n "$ASSET_ORIGIN" ] || [ -n "$ASSET_ALLOW_ORIGIN" ] || [ -n "$SERVER_SHARDS" ]; then
    case "$NGINX_RUNTIME_DIR" in
        ''|*"$NL"*|*[!A-Za-z0-9._/-]*|*..*|*/../*)
            echo "web-log.sh: invalid ANTS_NGINX_RUNTIME_DIR" >&2
            exit 1
            ;;
    esac
    if [ -f "$NGINX_SITE_CONF" ]; then
        mkdir -p "$NGINX_RUNTIME_DIR" && chmod 755 "$NGINX_RUNTIME_DIR" || {
            echo "web-log.sh: cannot create runtime nginx dir $NGINX_RUNTIME_DIR" >&2
            exit 1
        }
        rendered_site="$NGINX_RUNTIME_DIR/default.conf"
        sed \
            -e "s|^\([[:space:]]*resolver \)127\.0\.0\.11 |\1${DNS_RESOLVER} |" \
            -e "s|^\([[:space:]]*set \$[a-z_][a-z0-9_]* \)ants-server:\([0-9][0-9]*;\)|\1${SERVER_HOST}:\2|" \
            -e "s|^\([[:space:]]*set \$[a-z_][a-z0-9_]* \)ants-hub:\([0-9][0-9]*;\)|\1${HUB_HOST}:\2|" \
            "$NGINX_SITE_CONF" > "$rendered_site" || {
            echo "web-log.sh: failed to render $rendered_site" >&2
            exit 1
        }
        if [ -n "$ASSET_ORIGIN" ]; then
            rendered_tmp="$NGINX_RUNTIME_DIR/default.conf.tmp"
            sed \
                -e "s|img-src 'self' data: blob: https://cdn\.buymeacoffee\.com;|img-src 'self' data: blob: https://cdn.buymeacoffee.com ${ASSET_ORIGIN};|" \
                -e "s|connect-src 'self' \$ants_ws_sources;|connect-src 'self' ${ASSET_ORIGIN} \$ants_ws_sources;|" \
                -e "s|game \"\$ants_csp_common; script-src 'self' 'wasm-unsafe-eval' 'unsafe-eval';|game \"\$ants_csp_common; script-src 'self' ${ASSET_ORIGIN} 'wasm-unsafe-eval' 'unsafe-eval';|" \
                "$rendered_site" > "$rendered_tmp" && mv "$rendered_tmp" "$rendered_site" || {
                echo "web-log.sh: failed to inject ANTS_ASSET_ORIGIN CSP into $rendered_site" >&2
                exit 1
            }
            if [ -f "$HTML_DIR/index.html" ] || [ -f "$HTML_DIR/play.html" ]; then
                runtime_html="$NGINX_RUNTIME_DIR/html"
                mkdir -p "$runtime_html" && chmod 755 "$runtime_html" || {
                    echo "web-log.sh: cannot create runtime html dir $runtime_html" >&2
                    exit 1
                }
                override_blocks="$NGINX_RUNTIME_DIR/asset_html_locations.inc"
                : > "$override_blocks"
                for game_page in index.html play.html; do
                    if [ -f "$HTML_DIR/$game_page" ]; then
                        # Match double-quoted, single-quoted, minified unquoted (including empty `data-asset-origin= `), and bare `data-asset-origin` forms.
                        sed \
                            -e "s|data-asset-origin=\"[^\"]*\"|data-asset-origin=\"${ASSET_ORIGIN}\"|g" \
                            -e "s|data-asset-origin='[^']*'|data-asset-origin=\"${ASSET_ORIGIN}\"|g" \
                            -e "s|data-asset-origin=[^\"'[:space:]>]*\([[:space:]>]\)|data-asset-origin=\"${ASSET_ORIGIN}\"\1|g" \
                            -e "s|data-asset-origin=[^\"'[:space:]>]*\$|data-asset-origin=\"${ASSET_ORIGIN}\"|g" \
                            -e "s|data-asset-origin\([[:space:]>]\)|data-asset-origin=\"${ASSET_ORIGIN}\"\1|g" \
                            -e "s|data-asset-origin\$|data-asset-origin=\"${ASSET_ORIGIN}\"|g" \
                            "$HTML_DIR/$game_page" > "$runtime_html/$game_page" || {
                            echo "web-log.sh: failed to stamp $runtime_html/$game_page" >&2
                            exit 1
                        }
                        if grep -q 'data-asset-origin' "$HTML_DIR/$game_page" && ! grep -q -F "data-asset-origin=\"${ASSET_ORIGIN}\"" "$runtime_html/$game_page"; then
                            echo "web-log.sh: failed to stamp data-asset-origin into $runtime_html/$game_page" >&2
                            exit 1
                        fi
                        chmod 644 "$runtime_html/$game_page" || :
                        cat >> "$override_blocks" <<EOF

    location = /${game_page} {
        root ${runtime_html};
        error_page 500 502 503 504 /50x.html;
        add_header Cache-Control "no-cache, must-revalidate" always;
        add_header Content-Security-Policy \$ants_csp always;
        add_header X-Frame-Options \$ants_frame_options always;
        add_header Referrer-Policy \$ants_referrer_policy always;
        add_header Permissions-Policy \$ants_permissions_policy always;
        add_header Cross-Origin-Opener-Policy "same-origin" always;
        add_header Cross-Origin-Embedder-Policy "require-corp" always;
        add_header X-Content-Type-Options "nosniff" always;
        add_header Strict-Transport-Security "max-age=604800" always;
    }
EOF
                    fi
                done
                if [ -s "$override_blocks" ]; then
                    ANTS_AWK_INC="$override_blocks" awk '
                        !done && index($0, "location ~* \\.(html|css|js)$ {") > 0 {
                            inc = ENVIRON["ANTS_AWK_INC"]
                            while ((getline line < inc) > 0) print line
                            close(inc)
                            done = 1
                        }
                        { print }
                    ' "$rendered_site" > "$rendered_tmp" && mv "$rendered_tmp" "$rendered_site" || {
                        echo "web-log.sh: failed to inject runtime game HTML locations into $rendered_site" >&2
                        exit 1
                    }
                fi
                rm -f "$override_blocks"
            fi
        fi
        if [ -n "$ASSET_ALLOW_ORIGIN" ]; then
            rendered_tmp="$NGINX_RUNTIME_DIR/default.conf.tmp"
            escaped_allow=$(printf '%s' "$ASSET_ALLOW_ORIGIN" | sed -e 's/\./\\./g' -e 's/\[/\\[/g' -e 's/\]/\\]/g')
            ANTS_AWK_PAT="$escaped_allow" ANTS_AWK_VAL="$ASSET_ALLOW_ORIGIN" awk '
                index($0, "map \"$request_method $uri|$http_origin\" $ants_asset_cors_origin {") > 0 {
                    in_cors = 1
                }
                in_cors && $0 ~ /^[[:space:]]*\}[[:space:]]*$/ {
                    printf "    \"~^(?:GET|HEAD) /assets/[0-9a-f]{8}/index\\.(?:data|wasm|js)\\|%s\\z\" \"%s\";\n", ENVIRON["ANTS_AWK_PAT"], ENVIRON["ANTS_AWK_VAL"]
                    in_cors = 0
                }
                { print }
            ' "$rendered_site" > "$rendered_tmp" && mv "$rendered_tmp" "$rendered_site" || {
                echo "web-log.sh: failed to inject ANTS_ASSET_ALLOW_ORIGIN into $rendered_site" >&2
                exit 1
            }
        fi
        if [ -n "$SERVER_SHARDS" ]; then
            rendered_tmp="$NGINX_RUNTIME_DIR/default.conf.tmp"
            shard_map_entries="$NGINX_RUNTIME_DIR/shard_ws_map.inc"
            parse_server_shards "$SERVER_SHARDS" "$shard_map_entries" || {
                echo "web-log.sh: invalid ANTS_SERVER_SHARDS" >&2
                exit 1
            }
            ANTS_AWK_SHARDS="$shard_map_entries" awk '
                !map_done && $0 ~ /^server[[:space:]]*\{/ {
                    print "map $uri $ants_shard_ws_target {"
                    print "    default \"\";"
                    inc = ENVIRON["ANTS_AWK_SHARDS"]
                    while ((getline line < inc) > 0) print line
                    close(inc)
                    print "}"
                    map_done = 1
                }
                index($0, "location ~ \"^/ws/[a-z0-9_-]{1,32}\\z\" {") > 0 {
                    in_ws_shard = 1
                }
                in_ws_shard && $0 ~ /^[[:space:]]*set \$ants_server [^;]+;/ {
                    print "        if ($ants_shard_ws_target = \"\") { return 404; }"
                    print "        set $ants_server $ants_shard_ws_target;"
                    in_ws_shard = 0
                    next
                }
                { print }
            ' "$rendered_site" > "$rendered_tmp" && mv "$rendered_tmp" "$rendered_site" || {
                rm -f "$shard_map_entries"
                echo "web-log.sh: failed to inject ANTS_SERVER_SHARDS into $rendered_site" >&2
                exit 1
            }
            rm -f "$shard_map_entries"
        fi
        chmod 644 "$rendered_site" || :
        if [ -f "$NGINX_MAIN_CONF" ]; then
            rendered_main="$NGINX_RUNTIME_DIR/nginx.conf"
            sed "s|include[[:space:]][[:space:]]*/etc/nginx/conf\.d/\*\.conf;|include ${rendered_site};|g" \
                "$NGINX_MAIN_CONF" > "$rendered_main" || {
                echo "web-log.sh: failed to render $rendered_main" >&2
                exit 1
            }
            if ! grep -q -F "$rendered_site" "$rendered_main"; then
                echo "web-log.sh: $NGINX_MAIN_CONF did not include /etc/nginx/conf.d/*.conf" >&2
                exit 1
            fi
            chmod 644 "$rendered_main" || :
            has_c=0
            for arg in "$@"; do
                if [ "$arg" = "-c" ]; then
                    has_c=1
                    break
                fi
            done
            if [ "$has_c" -eq 0 ]; then
                injected=0
                count=$#
                i=0
                while [ "$i" -lt "$count" ]; do
                    arg=$1
                    shift
                    set -- "$@" "$arg"
                    if [ "$injected" -eq 0 ]; then
                        case "$arg" in
                            nginx|nginx-debug|*/nginx|*/nginx-debug)
                                set -- "$@" "-c" "$rendered_main"
                                injected=1
                                ;;
                        esac
                    fi
                    i=$((i + 1))
                done
            fi
        fi
    fi
fi

# The folder can be entered (not read) by every user: the web server's workers run as a user of their own and open the new file by its name after a cut. The files are the web server's, and no one else's.
mkdir -p "$DIR" && chmod 711 "$DIR" || echo "web-log.sh: the folder $DIR cannot be made: the web server will say so" >&2

# The live file goes aside as a file of its own, which keeps the time of its last line as its own time: that is the time that prune reads. Two cuts in one second get two names. It is no cut when there is nothing to
# cut (the status says so: 1), and the command is told only after a real one.
cut_file() {
    [ -s "$live" ] || return 1
    stamp=$(date -u +%Y%m%dT%H%M%SZ)
    name="$DIR/web.$stamp.log"
    n=0
    while [ -e "$name" ]; do
        n=$((n + 1))
        name="$DIR/web.$stamp.$n.log"
    done
    mv "$live" "$name"
}

file_size() {
    # Use ls -ln (stat metadata, no open()) so root works even without DAC_OVERRIDE on 0600 nginx-owned log files.
    set -- $(ls -ln -- "$1" 2>/dev/null)
    [ $# -ge 5 ] || return 1
    case "$5" in
        ''|*[!0-9]*) return 1 ;;
    esac
    printf '%s\n' "$5"
}

prune_size() {
    [ "$MAX_BYTES" -gt 0 ] 2>/dev/null || return 0
    total=0
    for f in "$DIR"/web.*.log; do
        [ -f "$f" ] || continue
        sz=$(file_size "$f") || continue
        total=$((total + sz))
    done
    [ "$total" -le "$MAX_BYTES" ] && return 0
    for name in $(cd "$DIR" 2>/dev/null && ls -1tr web.*.log 2>/dev/null); do
        case "$name" in
            web.*.log) ;;
            *) continue ;;
        esac
        f="$DIR/$name"
        [ -f "$f" ] || continue
        [ "$total" -le "$MAX_BYTES" ] && break
        sz=$(file_size "$f") || sz=0
        rm -f "$f" && total=$((total - sz))
    done
}

prune() {
    find "$DIR" -maxdepth 1 -type f -name 'web.*.log' -mmin +$((KEEP_DAYS * 24 * 60)) -exec rm -f {} +
    prune_size
}

# At the start first: a container that was stopped for a while holds a live file with old lines in it, and it must not take the new ones into it. Nothing runs yet that could be told.
cut_file || :
prune || :

# Every tick: the cut, the command's new file (it opens the new file at once, and the lines that it was still writing to the old one are in the cut file, whose time is then the time of its last line), the deletion.
# Nothing here stops the command, and nothing in it waits for the loop: the loop is a process of its own, and a failure of any of its steps is the end of that step only.
(
    set +e
    while :; do
        sleep "$TICK"
        if cut_file; then
            kill -USR1 "$command_pid"
        fi
        prune
    done
) &
exec "$@"
