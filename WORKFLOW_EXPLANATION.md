# Complete Workflow Explanation: W26 Server-Client Load Balancing System

## 📋 Overview
This is a **multi-process, load-balanced file search system** with a main server (w26server) and two mirror servers (mirror1, mirror2) that distribute client connections based on a deterministic counter system. The client connects to the main server, which may redirect it to a mirror server if too many connections exist.

---

## 🏗️ System Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                         CLIENT (client.c)                        │
│  - User interface for commands                                   │
│  - Command syntax validation                                     │
│  - Redirect handling (auto-reconnect)                            │
│  - File download & extraction                                    │
└────────────┬──────────────────────────────┬──────────────────────┘
             │                              │
    Initial Connection            Redirect Connection
             │                              │
             ▼                              ▼
┌──────────────────────────┐   ┌──────────────────────────────┐
│   W26SERVER              │   │  Mirror1/Mirror2             │
│  (Main Entry Point)      │   │  (Load Balance Mirrors)      │
│  Port: 5000              │   │  Ports: 5001, 5002          │
│  - Connections 1-2       │   │  - Handle overflow clients   │
│  - Load balance router   │   │  - Same handlers as main     │
│  - Redirect logic        │   │  - Process file searches     │
└──┬───────────────────────┘   └──────────────────────────────┘
   │
   │ (Shared State)
   ▼
┌──────────────────────────┐
│ Shared Counter File      │
│ ~/.w26_connection_counter.txt
│ - Connection sequence #  │
│ - Used by all 3 servers  │
│ - File locking (fcntl)   │
└──────────────────────────┘
```

---

## 🔄 Complete Connection Workflow

### **PHASE 1: Client Initialization**

**File:** `client.c` → `main()` function

```
1. USER LAUNCHES CLIENT
   └─→ ./client 127.0.0.1 5000
       ├─ IP address: 127.0.0.1
       └─ Port: 5000 (w26server)

2. VALIDATE ARGUMENTS
   └─→ if (argumentCount != 3) → Print usage and exit

3. CREATE PROJECT DIRECTORY
   └─→ createProjectDirectoryIfNotExists()
       ├─ Checks if ~/project/ exists
       └─ Creates it if needed (for file downloads)

4. CONNECT TO SERVER
   └─→ socket(AF_INET, SOCK_STREAM, 0)
   └─→ connect() to specified IP:PORT
   └─→ printf("Successfully connected to server\n")

5. ENTER MAIN LOOP
   └─→ while(1) loop for user input
```

---

### **PHASE 2: User Command Input & Validation**

**File:** `client.c` → `main()` loop

```
PROMPT: "w26client$ "
   ↓
USER TYPES COMMAND (e.g., "dirlist -a" or "fz 1000 5000")
   ↓
CLIENT-SIDE VALIDATION via validateCommandSyntax()
   ├─ Purpose: Early error detection before sending to server
   ├─ Checks syntax for:
   │  ├─ dirlist -a / dirlist -t
   │  ├─ fn <filename>
   │  ├─ fz <size1> <size2>
   │  ├─ ft <ext1> [ext2] [ext3]
   │  ├─ fdb <date> / fda <date>
   │  └─ quitc
   │
   ├─ Validates parameters:
   │  ├─ Integer parsing via parseIntegerFromString()
   │  ├─ Long integer parsing via parseLongIntegerFromString()
   │  ├─ Date format YYYY-MM-DD via isValidDateFormat()
   │  └─ Range checks (e.g., size1 <= size2)
   │
   └─ If INVALID: Print error, re-prompt
   └─ If VALID: Proceed to send

SAVE COMMAND FOR REDIRECT
   └─→ strcpy(commandToResendAfterRedirect, userCommand)
   └─→ hasCommandToResend = 1
       (Used later if redirect happens)

SEND COMMAND TO SERVER
   └─→ send(socket, command, strlen(command), 0)
```

**Functions in client.c:**

| Function | Purpose |
|----------|---------|
| `validateCommandSyntax()` | Check syntax & parameter validity before sending |
| `trimWhitespaceFromInputString()` | Remove leading/trailing spaces |
| `parseIntegerFromString()` | Convert string to int with error checking |
| `parseLongIntegerFromString()` | Convert string to long with error checking |
| `isValidDateFormat()` | Validate YYYY-MM-DD format |

---

### **PHASE 3: Server Connection Acceptance & Load Balancing**

**File:** `w26server.c` → `main()` → accept loop

```
STEP 1: SERVER STARTS
   └─→ ./w26server 5000 5001 5002
       ├─ Main server port: 5000
       ├─ Mirror1 redirect port: 5001
       ├─ Mirror2 redirect port: 5002
       └─ Prints: "Load-balance redirect targets: mirror1=5001, mirror2=5002"

STEP 2: INITIALIZE SHARED COUNTER
   └─→ initSharedCounterPath()
       ├─ Creates path: ~/.w26_connection_counter.txt
       └─ All 3 servers share this file

STEP 3: RESET COUNTER FOR FRESH START
   └─→ resetSharedConnectionCounterForFreshStart()
       └─ Writes "0" to counter file

STEP 4: LISTEN FOR CONNECTIONS
   └─→ bind() → listen()
   └─→ while(1) { accept() }
       └─ Wait for client connections

STEP 5: ACCEPT CLIENT CONNECTION
   └─→ accept(serverSocket, clientAddress, addressLen)
       ├─ Get next incoming client
       ├─ Record client IP:PORT
       └─ Create socket descriptor for communication

STEP 6: GET GLOBAL CONNECTION NUMBER
   └─→ acquireGlobalConnectionNumber()
       ├─ Opens ~/.w26_connection_counter.txt
       ├─ Applies fcntl() write lock (F_WRLCK)
       ├─ Reads current value (e.g., 0)
       ├─ Increments it (becomes 1)
       ├─ Writes back to file (now 1)
       ├─ Releases lock
       └─ Returns connection # 1
       
   EXAMPLE SEQUENCE:
   Connection 1 → counter=1 → value=1
   Connection 2 → counter=1 → value=2
   Connection 3 → counter=2 → value=3
   Connection 4 → counter=3 → value=4
   ... and so on

STEP 7: DETERMINE SERVER FOR THIS CONNECTION
   └─→ determineWhichServerShouldHandleConnection(connectionNumber)
       
       Load Balancing Logic:
       ┌─────────────────────────────────────────────┐
       │ Connection #1-2 → w26server (return 0)      │
       │ Connection #3-4 → mirror1 (return 1)        │
       │ Connection #5-6 → mirror2 (return 2)        │
       │ Connection #7+  → Round-robin (7%3=1, etc)  │
       └─────────────────────────────────────────────┘

STEP 8: DECISION POINT
   IF serverToHandle == 0 (This server handles it)
       └─→ fork() child process
           ├─ Child: close(listenSocket)
           └─ Child: crequest(clientSocket) [handle request]
   
   ELSE (Redirect to mirror)
       └─→ Get server IP from getsockname()
       └─→ Build REDIRECT message:
           ├─ If mirror1: "REDIRECT 127.0.0.1 5001"
           └─ If mirror2: "REDIRECT 127.0.0.1 5002"
       └─→ send(clientSocket, redirectMessage, len, 0)
       └─→ close(clientSocket)
```

**Key Variables in w26server.c:**

| Variable | Type | Purpose |
|----------|------|---------|
| `configuredMirror1Port` | int | Runtime port for mirror1 redirects (default: main_port + 1) |
| `configuredMirror2Port` | int | Runtime port for mirror2 redirects (default: main_port + 2) |
| `sharedConnectionCounterFilePath` | char[512] | Full path to shared counter file |
| `totalClientConnectionsHandledByThisServer` | int | Count of connections this server handled |

---

### **PHASE 4: Client Receives Redirect or Normal Response**

**File:** `client.c` → `receiveAndHandleServerResponse()`

```
RECEIVE FIRST PACKET FROM SERVER
   └─→ recv(socket, responseBuffer, 8192, 0)
       └─ First 8192 bytes determine response type

CHECK RESPONSE TYPE:
   ├─ Starts with "REDIRECT"?
   │  ├─ YES:
   │  │  └─→ sscanf(buffer, "REDIRECT %s %d", hostname, &port)
   │  │  └─→ printf("Redirecting to %s:%d...\n", hostname, port)
   │  │  └─→ Return 1 (redirect flag)
   │  │
   │  └─ In main() loop:
   │     └─→ Close current socket
   │     └─→ Create new socket
   │     └─→ Connect to hostname:port
   │     └─→ Resend saved command (commandToResendAfterRedirect)
   │     └─→ Continue receiving response
   │
   ├─ Starts with "FILESIZE"?
   │  ├─ YES: Binary tar.gz file incoming
   │  │  ├─ Parse: "FILESIZE <bytes>"
   │  │  ├─ Open file: ~/project/temp.tar.gz
   │  │  ├─ Read exact # of bytes specified
   │  │  ├─ Write to file
   │  │  ├─ Close file
   │  │  ├─ Extract: tar xzf ~/project/temp.tar.gz
   │  │  └─ Print "Archive extracted successfully"
   │  │
   │  └─ Text response
   │     └─→ Print: "Server response: <text>"
   │
   └─ Return 0 (normal response handled)
```

---

### **PHASE 5: Server-Side Command Processing**

**File:** `w26server.c` / `mirror1.c` / `mirror2.c` → `crequest()` function

```
CHILD PROCESS RECEIVES COMMAND
   ├─ In fork() child: crequest(clientSocket)
   └─→ while(1) loop to handle multiple commands per connection
   
COMMAND PROCESSING:
   ├─ Receive: recv(clientSocket, commandBuffer, 1024, 0)
   │
   ├─ Parse command:
   │
   ├─ IF "dirlist -a"
   │  └─→ handleDirlistAlphabetical(clientSocket)
   │      ├─ opendir(HOME)
   │      ├─ readdir() loop to get all entries
   │      ├─ Store in: DirectoryEntryWithTimestamp[] array
   │      ├─ qsort() by name using compareDirectoriesByName()
   │      ├─ Format response string
   │      └─ send() response to client
   │
   ├─ IF "dirlist -t"
   │  └─→ handleDirlistByCreationTime(clientSocket)
   │      ├─ Same as above but qsort() by time
   │      └─ compareDirectoriesByCreationTime()
   │
   ├─ IF "fn <filename>"
   │  └─→ handleFileNameSearch(clientSocket, filename)
   │      ├─ nftw() tree walk from HOME
   │      ├─ Callback: fileTreeWalkCallbackForNameSearch()
   │      ├─ Find first file matching name
   │      ├─ Return file details (perms, size, time)
   │      └─ send() to client
   │
   ├─ IF "fz <size1> <size2>"
   │  └─→ handleFileSizeRangeSearch(clientSocket, size1, size2)
   │      ├─ nftw() tree walk
   │      ├─ Callback: fileTreeWalkCallbackForSizeRangeSearch()
   │      ├─ Find all files: size1 ≤ filesize ≤ size2
   │      ├─ Create tar archive:
   │      │  ├─ Write file list to temp file
   │      │  ├─ tar czf archive --files-from temp
   │      │  └─ Remove temp list
   │      ├─ Send "FILESIZE <bytes>"
   │      ├─ Send tar.gz binary data
   │      └─ Remove tar archive
   │
   ├─ IF "ft <ext1> [ext2] [ext3]"
   │  └─→ handleFileTypeExtensionSearch(clientSocket, extensions[], count)
   │      ├─ nftw() tree walk
   │      ├─ Callback: fileTreeWalkCallbackForExtensionSearch()
   │      ├─ Find all files matching extensions
   │      ├─ Create tar archive (same as fz)
   │      └─ Send to client
   │
   ├─ IF "fdb <YYYY-MM-DD>"
   │  └─→ handleFilesCreatedBeforeDate(clientSocket, dateString)
   │      ├─ Convert dateString to time_t
   │      ├─ nftw() tree walk
   │      ├─ Callback: fileTreeWalkCallbackForDateBeforeSearch()
   │      ├─ Find files: creationTime < targetTime
   │      ├─ Create tar archive
   │      └─ Send to client
   │
   ├─ IF "fda <YYYY-MM-DD>"
   │  └─→ handleFilesCreatedAfterDate(clientSocket, dateString)
   │      ├─ Convert dateString to time_t
   │      ├─ nftw() tree walk
   │      ├─ Callback: fileTreeWalkCallbackForDateAfterSearch()
   │      ├─ Find files: creationTime > targetTime
   │      ├─ Create tar archive
   │      └─ Send to client
   │
   ├─ IF "quitc"
   │  └─→ send(clientSocket, "ACK", 3, 0)
   │  └─→ close(clientSocket)
   │  └─→ exit(EXIT_SUCCESS)
   │       [Child process terminates]
   │
   └─ IF unknown command
      └─→ send(clientSocket, "Invalid command", 15, 0)
         └─ Continue loop (allow retry)
```

---

## 📁 Global Variables & Their Purposes

### **In w26server.c / mirror1.c / mirror2.c:**

| Variable Name | Type | Scope | Purpose |
|---|---|---|---|
| `configuredMirror1Port` | int | Global | Port to redirect to mirror1 (runtime configured) |
| `configuredMirror2Port` | int | Global | Port to redirect to mirror2 (runtime configured) |
| `sharedConnectionCounterFilePath` | char[512] | Global | Path to ~/.w26_connection_counter.txt |
| `totalClientConnectionsHandledByThisServer` | int | Global | Counter for connections this process handled |
| `fileSearchCompletedFlag` | int | Global | Flag to stop file tree walk when match found |
| `matchingFilesPathCollectionArray` | char*[500] | Global | Array storing matching file paths |
| `matchingFilesCount` | int | Global | Count of files in matchingFilesPathCollectionArray |
| `activeMinimumSizeForSearch` | long | Global | Current size range min for "fz" search |
| `activeMaximumSizeForSearch` | long | Global | Current size range max for "fz" search |
| `activeExtensionSearchTerms` | char*[3] | Global | Extensions for "ft" search (up to 3) |
| `activeExtensionSearchCount` | int | Global | How many extensions in activeExtensionSearchTerms |
| `activeDateSearchCutoffTimestamp` | time_t | Global | Cutoff date for "fdb"/"fda" searches |
| `currentTreeWalkFileDescriptor` | int | Global | File descriptor for nftw() walking |
| `searchResultFilePath` | char[4096] | Global | Current file being examined in tree walk |
| `searchResultFileStatInfo` | struct stat | Global | Stat info of current file in tree walk |

### **In client.c:**

| Variable Name | Type | Scope | Purpose |
|---|---|---|---|
| `redirectHostname` | char[256] | Global | Server hostname to redirect to |
| `redirectPort` | int | Global | Server port to redirect to |
| `commandToResendAfterRedirect` | char[1024] | Global | Saved command to re-execute after redirect |
| `hasCommandToResend` | int | Global | Flag: command needs resending after redirect |

---

## 📂 File-Based Variables (Persistent Storage)

### **Shared Counter File: `~/.w26_connection_counter.txt`**

```
Purpose: Maintain global connection sequence across all 3 server processes

Content: Single number (ASCII string)
Example:
  "0"  ← Fresh start
  "1"  ← After 1st client connection
  "5"  ← After 5th client connection

Usage:
  ├─ acquireGlobalConnectionNumber():
  │  ├─ Open file (create if not exists)
  │  ├─ Apply fcntl() write lock (F_WRLCK)
  │  ├─ Read current value
  │  ├─ Increment
  │  ├─ Write back
  │  ├─ Release lock
  │  └─ Return value
  │
  └─ Multiple servers can safely read/write:
     ├─ File locking prevents race conditions
     └─ All servers see same sequence

Why Needed:
  └─ Ensure deterministic load balancing
     even with multiple servers running
```

### **Temporary Files Created During Operation:**

| File | Creator | Lifetime | Purpose |
|------|---------|----------|---------|
| `~/.w26_temp.tar.gz` | Server (any) | During "fz"/"ft"/"fdb"/"fda" | Archive of matching files |
| `~/.w26_tar_list.txt` | Server (any) | During archive creation | List of files for tar to package |
| `~/project/temp.tar.gz` | Client | Until extracted | Downloaded archive (persistent) |

---

## 🔄 Sequence Diagrams

### **Scenario 1: Client connection 1-2 (Handled by w26server)**

```
Client                      w26server                 Counter File
  │                             │                          │
  ├─────────────Conn 1────────→ │                          │
  │                             ├─────Read/Lock───────────→│
  │                             │←─────Return: 1──────────│
  │                             ├──────Unlock───────────→│
  │                             │                          │
  │  (determineWhichServer(1))  │                          │
  │  Returns: 0 (w26server)     │                          │
  │                             │                          │
  │                  fork()──── │                          │
  │                  Parent: accept next              Child: handle
  │                             │                    
  │  Send command: "dirlist -a"─→│
  │                             ├─→ Process
  │                             ├─→ Format response
  │←─── Response: dir list ────│
  │                             │
```

### **Scenario 2: Client connection 3 (Redirected to mirror1)**

```
Client                      w26server          mirror1           Counter File
  │                             │                 │                   │
  ├─────────────Conn 3────────→ │                 │                   │
  │                             ├──────Read/Lock─────────────────────→│
  │                             │←──────Return: 3──────────────────┤
  │                             ├───────Unlock─────────────────────→│
  │                             │                 │                   │
  │  (determineWhichServer(3))  │                 │                   │
  │  Returns: 1 (mirror1)       │                 │                   │
  │                             │                 │                   │
  │  ← "REDIRECT 127.0.0.1 5001"─│                 │                   │
  │  (close connection)         │                 │                   │
  │                             │                 │                   │
  ├─────────New Conn to 5001───────────────────→ │                   │
  │                                              ├──Ready to handle
  │  Send command: "dirlist -t"────────────────→ │
  │                                              ├─→ Process
  │  ← Response: dir by time ──────────────────── │
  │                                              │
```

### **Scenario 3: Three Parallel Clients**

```
Timeline:     w26server         mirror1          mirror2
              (Port 5000)    (Port 5001)      (Port 5002)

Client #1 ──→ Conn#1 (Server handles) ────→ printf("Served")
                ↓
              Reads Counter: 0→1

Client #2 ──→ Conn#2 (Server handles) ────→ printf("Served")  
                ↓
              Reads Counter: 1→2

Client #3 ──→ Conn#3 (REDIRECT! ≥3) ──→ "REDIRECT 127.0.0.1 5001"
                ↓                            ↓
              Reads Counter: 2→3      mirror1 handles Conn#3
              
              Closes & reopens        ← Response sent

Client #4 ──→ Conn#4 (REDIRECT! ≥3) ──→ "REDIRECT 127.0.0.1 5001"
                ↓                            ↓
              Reads Counter: 3→4      mirror1 handles Conn#4
              
              Closes & reopens        ← Response sent

Client #5 ──→ Conn#5 (REDIRECT! ≥5) ──→ "REDIRECT 127.0.0.1 5002"
                ↓                            ↓
              Reads Counter: 4→5      mirror2 handles Conn#5
              
              Closes & reopens        ← Response sent
```

---

## 🔐 File Locking Mechanism

**Why File Locking?** Multiple servers access the counter file simultaneously. Without locking, race conditions occur.

**How It Works in `acquireGlobalConnectionNumber()`:**

```c
struct flock lockConfiguration = {0};
lockConfiguration.l_type = F_WRLCK;      // Write lock (exclusive)
lockConfiguration.l_whence = SEEK_SET;   // Start position
lockConfiguration.l_start = 0;           // Lock from byte 0
lockConfiguration.l_len = 0;             // Lock entire file (0 = all)

fcntl(fileDescriptor, F_SETLK, &lockConfiguration);
  // Blocks other processes from accessing until released

// ... read/write counter ...

lockConfiguration.l_type = F_UNLCK;      // Release lock
fcntl(fileDescriptor, F_SETLK, &lockConfiguration);
```

**Execution Order (2 processes trying simultaneously):**

```
w26server:                          mirror1:
┌─────────────────────┐            ┌─────────────────────┐
│ Open counter file   │            │ Open counter file   │
├─────────────────────┤            ├─────────────────────┤
│ Apply write lock ✓  │            │ Apply write lock... │(waits)
├─────────────────────┤            ├─────────────────────┤
│ Read: 5             │            │ (blocked)           │
├─────────────────────┤            ├─────────────────────┤
│ Increment: 6        │            │ (blocked)           │
├─────────────────────┤            ├─────────────────────┤
│ Write: 6            │            │ (blocked)           │
├─────────────────────┤            ├─────────────────────┤
│ Release lock        │            │ Apply write lock ✓  │
└─────────────────────┘            ├─────────────────────┤
                                    │ Read: 6             │
                                    ├─────────────────────┤
                                    │ Increment: 7        │
                                    ├─────────────────────┤
                                    │ Write: 7            │
                                    ├─────────────────────┤
                                    │ Release lock        │
                                    └─────────────────────┘
```

---

## 🌳 File Tree Walking (nftw) Process

Used for commands: `fn`, `fz`, `ft`, `fdb`, `fda`

```
nftw(basePath, callback, openFileDescriptors, flags)
   ├─ basePath: "$HOME"
   ├─ callback: Function called for EACH file/directory
   ├─ openFileDescriptors: 20 (max open handles)
   └─ flags: FTW_PHYS (don't follow symlinks)

Callback Function Called For Each Path:
   ├─ filePath: Full path to file
   ├─ fileStatistics: struct stat with perms, size, time
   ├─ fileTypeFlag: FTW_F (file), FTW_D (dir), FTW_SL (symlink)
   └─ ftwStruct: Additional walk info

Example for "fz 1000 5000" (find files 1000-5000 bytes):

Traversal:
  HOME/
    ├─ file1.txt (500 bytes)  → Callback: 500 NOT in range [1000-5000]
    ├─ file2.txt (3000 bytes) → Callback: 3000 in range → Add to array
    ├─ dir1/
    │  ├─ nested.c (1500 bytes) → in range → Add to array
    │  └─ config.ini (800 bytes) → NOT in range
    └─ dir2/
       └─ archive.zip (2500 bytes) → in range → Add to array

matchingFilesPathCollectionArray = [
    "HOME/file2.txt",
    "HOME/dir1/nested.c",
    "HOME/dir2/archive.zip"
]
matchingFilesCount = 3
```

---

## 📊 Command Processing Flow Summary

```
┌──────────────────────────────────────────────────────────────┐
│ CLIENT SIDE                                                  │
├──────────────────────────────────────────────────────────────┤
│ 1. User input: "fz 1000 5000"                               │
│ 2. validateCommandSyntax() checks it                         │
│ 3. Creates socket & connects to w26server 5000             │
│ 4. send() command to server                                │
│ 5. Waits for response via recv()                           │
│ 6. If REDIRECT: Re-connect and resend                      │
│ 7. If FILESIZE: Download tar.gz & extract                │
│ 8. If text: Display response                              │
└──────────────────────────────────────────────────────────────┘
                            ↓
┌──────────────────────────────────────────────────────────────┐
│ SERVER SIDE (w26server/mirror1/mirror2)                      │
├──────────────────────────────────────────────────────────────┤
│ 1. accept() client connection                               │
│ 2. Get global connection # from counter file                │
│ 3. decide if this server handles or redirect                │
│ 4. If redirect: send REDIRECT message & close              │
│ 5. If handle: fork() child                                 │
│    ├─ recv() command from client                           │
│    ├─ Parse command type                                   │
│    ├─ Call handler function (handleDirlist, handleFz, etc)│
│    │  ├─ nftw() tree walk if needed                        │
│    │  ├─ Build response or tar archive                     │
│    │  └─ send() response to client                         │
│    └─ Loop for next command or exit                        │
└──────────────────────────────────────────────────────────────┘
```

---

## 🎯 Key Design Decisions

| Decision | Reason |
|----------|--------|
| **Shared Counter File** | Allows deterministic load balancing across 3 independent processes |
| **File Locking (fcntl)** | Prevents race conditions when multiple servers access counter simultaneously |
| **fork() in w26server** | Each client runs in isolated child process, parent can accept more connections |
| **Client-side validation** | Reduce server load; catch syntax errors early |
| **Redirect at connection time** | Decide load balance BEFORE processing command |
| **Tar archives for bulk results** | Efficient transfer of multiple files to client |
| **Hardcoded load ratios (1-2, 3-4, 5-6)** | Predictable for testing; easy to explain in viva |
| **nftw() for directory traversal** | Efficient, handles deep nested structures with bounded file descriptors |

---

## 🚀 Example End-to-End Scenario

```
SETUP:
  ./w26server 5000 5001 5002        [Terminal 1]
  ./mirror1 5001                       [Terminal 2]  
  ./mirror2 5002                       [Terminal 3]

SESSION:
  ./client 127.0.0.1 5000            [Terminal 4]
  w26client$ dirlist -a               [Connection #1 → w26server]
    [Lists directories alphabetically]
  
  w26client$ fz 1000 5000             [Still Connection #1]
    [Finds files 1000-5000 bytes, creates tar, downloads & extracts]
  
  [In Terminal 5]:
  ./client 127.0.0.1 5000            [Connection #2 → w26server]
  w26client$ fn myfile.txt            [Finds file, displays details]

  [In Terminal 6]:
  ./client 127.0.0.1 5000            [Connection #3 → REDIRECT to mirror1:5001]
    [Auto-reconnects in background]
  w26client$ ft c txt                 [Mirror1 handles this]
    [Finds .c and .txt files]

INTERNAL STATE:
  Counter file now contains: "3"
  w26server handled: 2 connections (1, 2)
  mirror1 handling: connection 3
  mirror2 ready for connection 4 (when it exceeds connection #4)
```

---

## ✅ Checklist: Understanding Complete Workflow

- [x] Client connects to main w26server
- [x] w26server checks global counter file
- [x] Load-balanced decision (which server handles)
- [x] Redirect happens transparently to client
- [x] Client validates commands before sending
- [x] Server processes commands (search, tree walk, tar)
- [x] Responses sent as text or binary (FILESIZE prefix)
- [x] File locking prevents race conditions
- [x] Child processes (fork) handle clients independently
- [x] Shared state (counter, search variables) managed safely

