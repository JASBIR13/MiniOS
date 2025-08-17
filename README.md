# MiniOS: A Userspace Operating System Toolkit in C

MiniOS is a modular runtime system written in C that simulates essential operating system features in user space.

It is designed as an educational toolkit to explore concepts like memory management, networking, file systems, and service hosting without requiring kernel-level development.

The project is modular — each component (ping, memory simulator, encryptor, filesystem, webserver) is an independent "mini-tool", but they all share a common runtime (custom allocator and CLI interface).

---

## Features

1. Core Runtime

* Custom Memory Allocator: Implements mini_malloc() and mini_free(), used across all modules instead of malloc/free.
* Common Utilities: Shared error logging, command-line parsing, and buffer management.
* Modular CLI: All tools are accessible from a single binary using subcommands.

2. Process Utilities

* Ping Clone:
  * Uses raw ICMP sockets (IPv4/IPv6 supported).
  * Measures RTT (min/avg/max/mdev).
  * TCP fallback if ICMP is blocked (connect to port 80).
  * Colored output for success/failure.
* Virtual Memory Simulator:
  * Simulates demand paging with configurable frame count.
  * Supports replacement policies: FIFO, LRU, CLOCK.
  * Tracks reads, writes, page faults, replacements, and hit ratio.
  * Reads memory traces from input files.

3. File System & Security

* File Encryptor/Decryptor:
  * XOR + Shift-based cipher for demonstration.
  * Works on arbitrary files (text or binary).
  * Uses custom allocator for buffer management.
* Mini Filesystem (minifs.img):
  * All files stored inside a single "disk image" file.
  * Commands:
    * ls → list stored files
    * cat  → display file contents
    * write   → create/overwrite a file
  * Simple metadata and storage format inside minifs.img.

4. Networking & Services

* Web Server:
  * Lightweight HTTP server implemented using sockets.
  * Serves static files from the working directory.
  * Supports multiple clients (fork per connection).
  * Graceful shutdown with Ctrl+C.

---

## Project Structure

minios/

├── include/

│   └── allocator.h        (header for memory allocator)

├── src/

│   ├── main.c             (entry point, CLI dispatcher)

│   ├── allocator.c        (custom memory manager)

│   ├── ping.c             (ping clone implementation)

│   ├── encryptor.c        (file encryption/decryption tool)

│   ├── webserver.c        (HTTP server)

│   ├── vm_simulator.c     (virtual memory paging simulator)

│   └── minifs.c           (mini filesystem implementation)

├── Makefile               (build instructions)

└── README.txt             (this file)

---

## Build Instructions

1. Clone the repository:

   cd minios
2. Build project:

   make
3. Clean build artifacts:

   make clean

The build generates the binary:

./minios

---

## Usage

MiniOS uses a subcommand-based CLI:

./minios [command] [options]

Available Commands:

* ping  [count] [timeout_ms] [interval_ms] [size]
* encrypt
* decrypt
* runserver
* memsim   [FIFO|LRU|CLOCK]
* minifs ls
* minifs write
* minifs cat

Examples:

./minios ping google.com

./minios encrypt secret.txt secret.enc

./minios decrypt secret.enc recovered.txt

./minios runserver 8080

./minios memsim trace/trace.txt 3 LRU

./minios minifs write hello.txt "Hello World"

./minios minifs cat hello.txt

./minios minifs ls

---

## Testing

Ping:

./minios ping 8.8.8.8

Memory Simulator:

./minios memsim trace/trace.txt 3 CLOCK

Encryption:

./minios encrypt file.txt file.enc

./minios decrypt file.enc file.out

Webserver:

./minios runserver 8080

Then open a browser at [http://localhost:8080](http://localhost:8080/)

Mini Filesystem:

./minios minifs write test.txt "OS Project"

./minios minifs cat test.txt

./minios minifs ls
