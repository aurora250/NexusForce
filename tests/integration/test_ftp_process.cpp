#include <gtest/gtest.h>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include "../helper/utils.hpp"
using namespace neforce;
using namespace neforce::ftp;

namespace {
    const char* ftp_server_script = R"PY(
import base64
import socket
import sys

port = int(sys.argv[1])
ready = sys.argv[2]

files = {
    '/hello.txt': bytearray(b'hello'),
    '/text.txt': bytearray(b'a\r\nb'),
}
dirs = {'/', '/sub'}
state = {
    'cwd': '/',
    'pasv': None,
    'active': None,
    'rest': 0,
    'type': 'I',
    'rnfr': None,
}

def norm(path):
    if not path:
        return state['cwd']
    if path.startswith('/'):
        base = path
    else:
        base = state['cwd'].rstrip('/') + '/' + path
    parts = []
    for item in base.split('/'):
        if item in ('', '.'):
            continue
        if item == '..':
            if parts:
                parts.pop()
            continue
        parts.append(item)
    return '/' + '/'.join(parts)

def parent(path):
    if path == '/':
        return '/'
    return path.rsplit('/', 1)[0] or '/'

def entries(path):
    prefix = '/' if path == '/' else path + '/'
    result = []
    for name in files:
        if name.startswith(prefix) and '/' not in name[len(prefix):]:
            result.append((name[len(prefix):], False, len(files[name])))
    for name in dirs:
        if name == path or not name.startswith(prefix):
            continue
        rest = name[len(prefix):]
        if rest and '/' not in rest:
            result.append((rest, True, 0))
    result.sort()
    return result

def list_payload(path):
    rows = ['total %d' % len(entries(path))]
    for name, is_dir, size in entries(path):
        if is_dir:
            rows.append('drwxr-xr-x 1 owner group 0 Jan 01 2024 ' + name)
        else:
            rows.append('-rw-r--r-- 1 owner group %d Jan 01 2024 %s' % (size, name))
    return ('\r\n'.join(rows) + '\r\n').encode()

def nlst_payload(path):
    return ('\r\n'.join(name for name, _, _ in entries(path)) + '\r\n').encode()

def mlsd_payload(path):
    rows = []
    for name, is_dir, size in entries(path):
        if is_dir:
            rows.append('type=dir;modify=20240101120000; ' + name)
        else:
            rows.append('type=file;size=%d;modify=20240101120000; %s' % (size, name))
    return ('\r\n'.join(rows) + ('\r\n' if rows else '')).encode()

def open_data():
    listener = state['pasv']
    if listener is not None:
        state['pasv'] = None
        data, _ = listener.accept()
        listener.close()
        return data
    target = state['active']
    if target is not None:
        state['active'] = None
        return socket.create_connection(target, 5)
    raise RuntimeError('no data connection mode')

listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
listener.bind(('127.0.0.1', port))
listener.listen(1)
with open(ready, 'w') as handle:
    handle.write('ready')

control, _ = listener.accept()
listener.close()
control.sendall(b'220 Python FTP test server ready\r\n')
reader = control.makefile('rb')

def reply(text):
    control.sendall(text.encode('utf-8') + b'\r\n')

while True:
    line = reader.readline()
    if not line:
        break
    command_line = line.decode('utf-8', 'replace').rstrip('\r\n')
    if not command_line:
        continue
    command, _, argument = command_line.partition(' ')
    command = command.upper()

    if command == 'USER':
        reply('331 User name okay, need password')
    elif command == 'PASS':
        reply('230 User logged in')
    elif command == 'SYST':
        reply('215 UNIX Type: L8')
    elif command == 'FEAT':
        control.sendall(
            b'211-Features:\r\n UTF8\r\n SIZE\r\n MDTM\r\n MLST type*;size*;modify*;\r\n'
            b' MLSD\r\n REST STREAM\r\n EPSV\r\n EPRT\r\n211 End\r\n')
    elif command == 'TYPE':
        state['type'] = argument.upper()
        reply('200 Type set to ' + state['type'])
    elif command == 'PWD':
        reply('257 "' + state['cwd'] + '"')
    elif command == 'CWD':
        target = norm(argument)
        if target in dirs:
            state['cwd'] = target
            reply('250 Directory changed')
        else:
            reply('550 Directory not found')
    elif command == 'CDUP':
        state['cwd'] = parent(state['cwd'])
        reply('250 Directory changed')
    elif command == 'MKD':
        target = norm(argument)
        if parent(target) in dirs and target not in dirs and target not in files:
            dirs.add(target)
            reply('257 "' + target + '" created')
        else:
            reply('550 Cannot create directory')
    elif command == 'RMD':
        target = norm(argument)
        if target != '/' and target in dirs and not any(name.startswith(target + '/') for name in dirs):
            dirs.remove(target)
            reply('250 Directory removed')
        else:
            reply('550 Cannot remove directory')
    elif command == 'DELE':
        target = norm(argument)
        if target in files:
            del files[target]
            reply('250 File deleted')
        else:
            reply('550 File not found')
    elif command == 'RNFR':
        target = norm(argument)
        if target in files or target in dirs:
            state['rnfr'] = target
            reply('350 Ready for RNTO')
        else:
            reply('550 File not found')
    elif command == 'RNTO':
        source = state['rnfr']
        target = norm(argument)
        state['rnfr'] = None
        if source in files:
            files[target] = files.pop(source)
            reply('250 Rename successful')
        elif source in dirs:
            dirs.remove(source)
            dirs.add(target)
            reply('250 Rename successful')
        else:
            reply('550 Rename failed')
    elif command == 'SIZE':
        target = norm(argument)
        if target in files:
            reply('213 ' + str(len(files[target])))
        else:
            reply('550 File not found')
    elif command == 'MDTM':
        target = norm(argument)
        if target in files:
            reply('213 20240101120000')
        else:
            reply('550 File not found')
    elif command == 'NOOP':
        reply('200 NOOP okay')
    elif command == 'REST':
        state['rest'] = int(argument)
        reply('350 Restarting at ' + argument)
    elif command == 'PASV':
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(('127.0.0.1', 0))
        listener.listen(1)
        state['pasv'] = listener
        data_port = listener.getsockname()[1]
        reply('227 Entering Passive Mode (127,0,0,1,%d,%d)' % (data_port // 256, data_port % 256))
    elif command == 'EPSV':
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(('127.0.0.1', 0))
        listener.listen(1)
        state['pasv'] = listener
        reply('229 Entering Extended Passive Mode (|||%d|)' % listener.getsockname()[1])
    elif command == 'PORT':
        values = [int(value) for value in argument.split(',')]
        state['active'] = ('.'.join(str(value) for value in values[:4]), values[4] * 256 + values[5])
        reply('200 PORT command successful')
    elif command == 'EPRT':
        delimiter = argument[0]
        fields = argument[1:].split(delimiter)
        state['active'] = (fields[1], int(fields[2]))
        reply('200 EPRT command successful')
    elif command in ('LIST', 'NLST', 'MLSD'):
        target = norm(argument)
        if target not in dirs:
            reply('550 Directory not found')
            continue
        reply('150 Opening data connection')
        data = open_data()
        if command == 'LIST':
            payload = list_payload(target)
        elif command == 'NLST':
            payload = nlst_payload(target)
        else:
            payload = mlsd_payload(target)
        data.sendall(payload)
        data.close()
        reply('226 Transfer complete')
    elif command in ('RETR', 'STOR', 'APPE'):
        target = norm(argument)
        if command == 'RETR' and target not in files:
            reply('550 File not found')
            continue
        if command != 'RETR' and parent(target) not in dirs and target not in files:
            reply('550 Directory not found')
            continue
        reply('150 Opening data connection')
        data = open_data()
        if command == 'RETR':
            payload = files[target][state['rest']:]
            state['rest'] = 0
            data.sendall(payload)
        else:
            chunks = []
            while True:
                chunk = data.recv(8192)
                if not chunk:
                    break
                chunks.append(chunk)
            payload = b''.join(chunks)
            if command == 'APPE':
                files[target] = bytearray(files.get(target, b'')) + bytearray(payload)
            elif state['rest'] > 0:
                existing = files.get(target, bytearray())
                offset = state['rest']
                existing[offset:offset + len(payload)] = payload
                files[target] = existing
                state['rest'] = 0
            else:
                files[target] = bytearray(payload)
                state['rest'] = 0
        data.close()
        reply('226 Transfer complete')
    elif command == 'MLST':
        target = norm(argument)
        if target in files:
            facts = 'type=file;size=%d;modify=20240101120000;' % len(files[target])
        elif target in dirs:
            facts = 'type=dir;modify=20240101120000;'
        else:
            reply('550 File not found')
            continue
        control.sendall(('250-Listing ' + target + '\r\n ' + facts + ' ' + target + '\r\n250 End\r\n').encode())
    elif command == 'AUTH':
        reply('502 AUTH not supported')
    elif command == 'PBSZ':
        reply('200 PBSZ=0')
    elif command == 'PROT':
        reply('200 Protection level set')
    elif command == 'QUIT':
        reply('221 Goodbye')
        break
    else:
        reply('502 Command not implemented')

control.close()
)PY";

    ports allocate_tcp_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback(ports{0}));
        const auto port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    string python_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "python";
#else
        return "python3";
#endif
    }

    bool wait_ready(const path& ready_file, const process& child, const int timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (ready_file.exists()) {
                return true;
            }
            if (!child.is_running()) {
                return false;
            }
            this_thread::sleep_for(milliseconds(50));
        }
        return false;
    }

    bool has_entry(const vector<ftp_list_entry>& entries, const string& name, const bool directory) {
        for (const auto& entry: entries) {
            if (entry.name == name && entry.is_directory == directory) {
                return true;
            }
        }
        return false;
    }

    string as_text(const vector<char>& data) {
        return data.empty() ? string{} : string{string_view(data.data(), data.size())};
    }
} // namespace


class FtpInteropTest : public ::testing::Test {
protected:
    process child_;
    ports port_;
    path ready_;

    void SetUp() override {
        port_ = allocate_tcp_port();
        const string ready_name = "ftp_interop_" + to_string(port_.value()) + ".tmp";
        ready_ = path::current_path() / ready_name.view();
        filesystem::remove(ready_);

        const string code = "import base64;exec(base64.b64decode('" + base64_encode(ftp_server_script) + "'))";
        child_.set_capture_stdout(true);
        child_.set_capture_stderr(true);
        try {
            child_.start(python_executable(), {"-u", "-c", code, to_string(port_.value()), ready_.str()});
        } catch (const exception&) {
            GTEST_SKIP() << "python3 is not available";
        }

        if (!wait_ready(ready_, child_)) {
            child_.terminate();
            child_.wait(2000);
            FAIL() << "python FTP server did not start: " << child_.stderr_output().data();
        }
    }

    void TearDown() override {
        if (child_.is_running()) {
            child_.terminate();
        }
        child_.wait(2000);
        filesystem::remove(ready_);
    }
};

TEST_F(FtpInteropTest, ClientAgainstPythonServer) {
    ftp_client client;
    client.connect("127.0.0.1", port_);
    client.login_anonymous();

    EXPECT_EQ(client.pwd(), "/");
    client.feat();
    EXPECT_TRUE(client.supports_feature("MLST"));
    EXPECT_TRUE(client.supports_feature("MLSD"));
    EXPECT_TRUE(client.supports_feature("SIZE"));
    EXPECT_TRUE(client.supports_feature("MDTM"));
    EXPECT_TRUE(client.syst().find("UNIX") != string::npos);

    const auto entries = client.list("/");
    EXPECT_TRUE(has_entry(entries, "hello.txt", false));
    EXPECT_TRUE(has_entry(entries, "sub", true));

    const auto names = client.nlst("/");
    ASSERT_EQ(names.size(), 3U);
    EXPECT_EQ(names[0], "hello.txt");
    EXPECT_EQ(names[1], "sub");
    EXPECT_EQ(names[2], "text.txt");

    const auto machine_entries = client.mlsd("/");
    EXPECT_TRUE(has_entry(machine_entries, "hello.txt", false));
    EXPECT_EQ(client.mlst("hello.txt").size, 5_B);

    EXPECT_EQ(client.file_size("hello.txt"), 5U);
    EXPECT_EQ(client.modified_time("hello.txt"), "20240101120000");
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    EXPECT_EQ(as_text(client.download_resume("hello.txt", 2)), "llo");

    client.upload_resume("hello.txt", "XY", 2, 1);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hXYlo");

    client.append("app.txt", "abc", 3);
    client.append("app.txt", "de", 2);
    EXPECT_EQ(client.file_size("app.txt"), 5U);
    EXPECT_EQ(as_text(client.download("app.txt")), "abcde");
    client.remove("app.txt");

    client.mkdir("d");
    client.cwd("d");
    EXPECT_EQ(client.pwd(), "/d");
    client.cdup();
    EXPECT_EQ(client.pwd(), "/");
    client.rmdir("d");

    client.upload("rn.txt", "x", 1);
    client.rename("rn.txt", "renamed.txt");
    EXPECT_EQ(client.file_size("renamed.txt"), 1U);
    client.remove("renamed.txt");

    client.set_data_connection_mode(data_connection_mode::active);
    EXPECT_TRUE(has_entry(client.list("/"), "hello.txt", false));
    EXPECT_EQ(as_text(client.download("hello.txt")), "hXYlo");
    client.set_data_connection_mode(data_connection_mode::passive);

    client.set_transfer_mode(transfer_mode::ascii);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(as_text(client.download("text.txt")), "a\r\nb");
#else
    EXPECT_EQ(as_text(client.download("text.txt")), "a\nb");
#endif
    client.upload("ascii.txt", "x\ny", 3);
    client.set_transfer_mode(transfer_mode::binary);
    EXPECT_EQ(as_text(client.download("ascii.txt")), "x\r\ny");
    client.remove("ascii.txt");

    client.noop();
    client.disconnect();
}
