// I wrote this client side terminal view to validating command syntax early and keep server-side errors lower or controlled.
// I also added redirect handling so user does not have to reconnect manually.
// As the part of the project we have to use fz,ft,etc commands so I save and extract tar.gz automatically because fz/ft/fdb/fda return file bundles.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <errno.h>
#include <ctype.h>

#define MAXIMUM_COMMAND_BUFFER_SIZE 1024
#define MAXIMUM_RESPONSE_BUFFER_SIZE 8192
#define CLIENT_PROJECT_DIRECTORY "project"
#define RECEIVED_TAR_FILE_NAME "temp.tar.gz"

// I declared these as global variables because redirect information is needed across multiple functions.
char redirectHostname[256] = {0};
int redirectPort = -1;
char commandToResendAfterRedirect[MAXIMUM_COMMAND_BUFFER_SIZE] = {0};
int hasCommandToResend = 0;

// Below are the FUNCTION PROTOTYPES
int validateCommandSyntax(char *userInputCommand);
void createProjectDirectoryIfNotExists(void);
void trimWhitespaceFromInputString(char *inputString);
int parseIntegerFromString(const char *stringValue, int *outputValue);
int parseLongIntegerFromString(const char *stringValue, long *outputValue);
int isValidDateFormat(const char *dateString);
int receiveAndHandleServerResponse(int connectedServerSocketDescriptor);

// UTILITY FUNCTIONS FOR INPUT VALIDATION AND PROCESSING

//
 // trimWhitespaceFromInputString()
 // USE CASE: Remove leading and trailing whitespace from a string
 // PARAMETERS: inputString - Pointer to string to be trimmed (modified in-place)
 //
void trimWhitespaceFromInputString(char *inputString) {
    if (inputString == NULL) return;
    
    //  Remove leading whitespace
    int firstNonWhitespaceIndex = 0;
    while (isspace((unsigned char)inputString[firstNonWhitespaceIndex])) {
        firstNonWhitespaceIndex++;
    }
    
    //  Shift non-whitespace portion to beginning
    if (firstNonWhitespaceIndex > 0) {
        memmove(inputString, inputString + firstNonWhitespaceIndex,
                strlen(inputString) - firstNonWhitespaceIndex + 1);
    }
    
    //  Remove trailing whitespace
    int lastCharacterIndex = strlen(inputString) - 1;
    while (lastCharacterIndex >= 0 && isspace((unsigned char)inputString[lastCharacterIndex])) {
        inputString[lastCharacterIndex] = '\0';
        lastCharacterIndex--;
    }
}

//
 // parseIntegerFromString() function 
 // WE used this to parsing an integer from a string with error checking
 // PARAMETERS USED: stringValue - String containing the integer
 //             outputValue - Pointer to store the parsed integer
 // RETURNS: 1 on success, 0 on failure
 //
int parseIntegerFromString(const char *stringValue, int *outputValue) {
    if (stringValue == NULL || outputValue == NULL) return 0;
    
    char *endPointer;
    long parsedValue = strtol(stringValue, &endPointer, 10);
    
    //  Checking for conversion errors
    if (endPointer == stringValue || *endPointer != '\0') {
        return 0; //  Conversion failed
    }
    
    *outputValue = (int)parsedValue;
    return 1; //  Conversion successful
}

//
 // parseLongIntegerFromString() function
 // Intend: Parsing a long integer from a string with error checking
 // PARAMETERS: stringValue - String containing the long integer
 //             outputValue - Pointer to store the parsed long integer
 // RETURNS: 1 on success, 0 on failure
 //
int parseLongIntegerFromString(const char *stringValue, long *outputValue) {
    if (stringValue == NULL || outputValue == NULL) return 0;
    
    char *endPointer;
    long parsedValue = strtol(stringValue, &endPointer, 10);
    
    //  Checking for conversion errors and negative values
    if (endPointer == stringValue || *endPointer != '\0' || parsedValue < 0) {
        return 0; //  Conversion failed or negative value
    }
    
    *outputValue = parsedValue;
    return 1; //  Conversion successful
}

//
 // isValidDateFormat()
 // Intend: Validating that a date string follows YYYY-MM-DD format
 // PARAMETERS: dateString - String undergoing validation
 // RETURNS: 1 if format is valid, 0 otherwise
 //
int isValidDateFormat(const char *dateString) {
    if (dateString == NULL || strlen(dateString) != 10) {
        return 0;
    }
    
    //  Checking format: YYYY-MM-DD
    if (dateString[4] != '-' || dateString[7] != '-') {
        return 0;
    }
    
    //  Checking that year, month, day parts are numeric
    for (int i = 0; i < 4; i++) {
        if (!isdigit((unsigned char)dateString[i])) return 0;
    }
    for (int i = 5; i < 7; i++) {
        if (!isdigit((unsigned char)dateString[i])) return 0;
    }
    for (int i = 8; i < 10; i++) {
        if (!isdigit((unsigned char)dateString[i])) return 0;
    }
    
    //  Validating month and day ranges
    int monthValue = atoi(dateString + 5);
    int dayValue = atoi(dateString + 8);
    
    if (monthValue < 1 || monthValue > 12 || dayValue < 1 || dayValue > 31) {
        return 0;
    }
    
    return 1;
}

//
 // validateCommandSyntax()
 // Intend: Validating the syntax of a user-entered command before sending to server
 //          This function checks command structure and parameter counts
 // PARAMETERS: userInputCommand - The command string undergoing validation
 // RETURNS: 1 if syntax is valid, 0 otherwise
 //
int validateCommandSyntax(char *userInputCommand) {
    if (userInputCommand == NULL || strlen(userInputCommand) == 0) {
        printf("ERROR: Empty command\n");
        return 0;
    }
    
    //  Make a copy to avoid modifying original
    char commandCopyForParsing[MAXIMUM_COMMAND_BUFFER_SIZE];
    strcpy(commandCopyForParsing, userInputCommand);
    trimWhitespaceFromInputString(commandCopyForParsing);
    
    //  Split command into tokens
    char commandTokenArray[10][256];
    int tokenCount = 0;
    
    char *tokenPointer = strtok(commandCopyForParsing, " ");
    while (tokenPointer != NULL && tokenCount < 10) {
        strcpy(commandTokenArray[tokenCount], tokenPointer);
        tokenCount++;
        tokenPointer = strtok(NULL, " ");
    }
    
    if (tokenCount == 0) {
        printf("ERROR: Empty command\n");
        return 0;
    }
    
    //  Validating specific commands
    
    //  "dirlist -a" or "dirlist -t"
    if (strcmp(commandTokenArray[0], "dirlist") == 0) {
        if (tokenCount != 2) {
            printf("ERROR: dirlist requires one option: -a (alphabetical) or -t (by time)\n");
            printf("USAGE: dirlist -a\n");
            printf("       dirlist -t\n");
            return 0;
        }
        if (strcmp(commandTokenArray[1], "-a") != 0 && strcmp(commandTokenArray[1], "-t") != 0) {
            printf("ERROR: Invalid option '%s'. Use -a or -t\n", commandTokenArray[1]);
            return 0;
        }
        return 1;
    }
    
    //  "fn <filename>" - file name search
    if (strcmp(commandTokenArray[0], "fn") == 0) {
        if (tokenCount != 2) {
            printf("ERROR: fn requires exactly one filename\n");
            printf("USAGE: fn <filename>\n");
            printf("EXAMPLE: fn sample.txt\n");
            return 0;
        }
        return 1;
    }
    
    //  "fz <size1> <size2>" - file size range search
    if (strcmp(commandTokenArray[0], "fz") == 0) {
        if (tokenCount != 3) {
            printf("ERROR: fz requires exactly two size parameters\n");
            printf("USAGE: fz <size1> <size2>\n");
            printf("EXAMPLE: fz 1240 12450\n");
            return 0;
        }
        
        long minimumSizeValue, maximumSizeValue;
        if (!parseLongIntegerFromString(commandTokenArray[1], &minimumSizeValue)) {
            printf("ERROR: '%s' is not a valid number for size1\n", commandTokenArray[1]);
            return 0;
        }
        if (!parseLongIntegerFromString(commandTokenArray[2], &maximumSizeValue)) {
            printf("ERROR: '%s' is not a valid number for size2\n", commandTokenArray[2]);
            return 0;
        }
        if (minimumSizeValue > maximumSizeValue) {
            printf("ERROR: size1 must be less than or equal to size2\n");
            printf("You provided: size1=%ld, size2=%ld\n", minimumSizeValue, maximumSizeValue);
            return 0;
        }
        return 1;
    }
    
    //  "ft <extension> [extension] [extension]" - file type search (1-3 extensions)
    if (strcmp(commandTokenArray[0], "ft") == 0) {
        if (tokenCount < 2 || tokenCount > 4) {
            printf("ERROR: ft requires 1 to 3 file extensions\n");
            printf("USAGE: ft <extension1> [extension2] [extension3]\n");
            printf("EXAMPLE: ft c txt\n");
            printf("         ft jpg bmp pdf\n");
            return 0;
        }
        return 1;
    }
    
    //  "fdb <date>" - files created before date
    if (strcmp(commandTokenArray[0], "fdb") == 0) {
        if (tokenCount != 2) {
            printf("ERROR: fdb requires exactly one date parameter\n");
            printf("USAGE: fdb <date>\n");
            printf("EXAMPLE: fdb 2026-01-01\n");
            return 0;
        }
        if (!isValidDateFormat(commandTokenArray[1])) {
            printf("ERROR: Invalid date format '%s'. Use YYYY-MM-DD\n", commandTokenArray[1]);
            return 0;
        }
        return 1;
    }
    
    //  "fda <date>" - files created after date
    if (strcmp(commandTokenArray[0], "fda") == 0) {
        if (tokenCount != 2) {
            printf("ERROR: fda requires exactly one date parameter\n");
            printf("USAGE: fda <date>\n");
            printf("EXAMPLE: fda 2026-03-31\n");
            return 0;
        }
        if (!isValidDateFormat(commandTokenArray[1])) {
            printf("ERROR: Invalid date format '%s'. Use YYYY-MM-DD\n", commandTokenArray[1]);
            return 0;
        }
        return 1;
    }
    
    //  "quitc" - quit and close connection
    if (strcmp(commandTokenArray[0], "quitc") == 0) {
        if (tokenCount != 1) {
            printf("ERROR: quitc does not take any parameters\n");
            printf("USAGE: quitc\n");
            return 0;
        }
        return 1;
    }
    
    //  Unknown command
    printf("ERROR: Unknown command '%s'\n", commandTokenArray[0]);
    printf("Valid commands are:\n");
    printf("  dirlist -a              (list directories alphabetically)\n");
    printf("  dirlist -t              (list directories by creation time)\n");
    printf("  fn <filename>           (find file by name)\n");
    printf("  fz <size1> <size2>      (find files by size range)\n");
    printf("  ft <ext1> [ext2] [ext3](find files by extension, up to 3)\n");
    printf("  fdb <date>              (find files created before date)\n");
    printf("  fda <date>              (find files created after date)\n");
    printf("  quitc                   (quit and disconnect)\n");
    return 0;
}

//
 // createProjectDirectoryIfNotExists()
 // Intend: Creating the ~/project directory if it doesn't exist
 //          This is where all downloaded files will be stored
 //
void createProjectDirectoryIfNotExists(void) {
    char *homeDirectoryPath = getenv("HOME");
    if (homeDirectoryPath == NULL) {
        fprintf(stderr, "ERROR: Could not determine home directory\n");
        return;
    }
    
    char projectDirectoryPath[512];
    snprintf(projectDirectoryPath, sizeof(projectDirectoryPath), "%s/%s", 
             homeDirectoryPath, CLIENT_PROJECT_DIRECTORY);
    
    //  Checking if directory exists
    struct stat directoryStatInfo;
    if (stat(projectDirectoryPath, &directoryStatInfo) == 0) {
        if (S_ISDIR(directoryStatInfo.st_mode)) {
            //  Directory already exists
            return;
        }
    }
    
    //  Creating the directory with permissions rwxr-xr-x (0755)
    if (mkdir(projectDirectoryPath, S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH) == 0) {
        printf("Created directory: %s\n", projectDirectoryPath);
    } else {
        perror("ERROR: Failed to create project directory");
    }
}

 // receiveAndHandleServerResponse() function
 // WE used this to receiving the response from the server
 //          For text responses, print to console
 //          For binary tar.gz files, extract to ~/project directory
 //          For REDIRECT messages, parsing and enabling reconnection
 // The connectedServerSocketDescriptor is used by Socket connected to server
 // RETURNS: 0 = normal response, 1 = redirect needed, -1 = disconnected
 //
int receiveAndHandleServerResponse(int connectedServerSocketDescriptor) {
    char responseHeaderBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    //  Receiving first part of response to determine type
    ssize_t firstBytesReceived = recv(connectedServerSocketDescriptor, 
                                       responseHeaderBuffer, 
                                       sizeof(responseHeaderBuffer) - 1, 0);
    
    if (firstBytesReceived <= 0) {
        printf("ERROR: Disconnected from server\n");
        return -1;
    }
    
    responseHeaderBuffer[firstBytesReceived] = '\0';
    
    //  Checking for REDIRECT message
    if (strncmp(responseHeaderBuffer, "REDIRECT", 8) == 0) {
        //  Parsing REDIRECT hostname port
        sscanf(responseHeaderBuffer, "REDIRECT %s %d", redirectHostname, &redirectPort);
        printf("Server response: %s\n", responseHeaderBuffer);
        printf("Redirecting to %s:%d...\n", redirectHostname, redirectPort);
        return 1; //  Indicate redirect needed
    }
    
    //  Checking if this is a binary tar file (prefixed by FILESIZE)
    if (strncmp(responseHeaderBuffer, "FILESIZE ", 9) == 0) {
        // I parse the exact file size sent by the server to avoid timeouts.
        long expectedTarSize = 0;
        sscanf(responseHeaderBuffer, "FILESIZE %ld", &expectedTarSize);
        
        printf("Receiving tar.gz file of size %ld bytes...\n", expectedTarSize);
        
        char *homeDirectoryPath = getenv("HOME");
        char tarFilePath[512];
        snprintf(tarFilePath, sizeof(tarFilePath), "%s/%s/%s",
                 homeDirectoryPath, CLIENT_PROJECT_DIRECTORY, RECEIVED_TAR_FILE_NAME);
        
        FILE *tarFilePointer = fopen(tarFilePath, "wb");
        if (!tarFilePointer) {
            perror("ERROR: Could not create file");
            return 0;
        }
        
        // I find where the actual tar data starts after the FILESIZE header.
        char *newlinePointer = strchr(responseHeaderBuffer, '\n');
        if (newlinePointer != NULL) {
            char *tarDataStart = newlinePointer + 1;
            long initialTarBytesReceived = firstBytesReceived - (tarDataStart - responseHeaderBuffer);
            
            if (initialTarBytesReceived > 0) {
                // I write any tar bytes that arrived in the first recv batch.
                long bytesToWrite = initialTarBytesReceived;
                if (bytesToWrite > expectedTarSize) {
                     bytesToWrite = expectedTarSize;
                }
                fwrite(tarDataStart, 1, bytesToWrite, tarFilePointer);
                expectedTarSize -= bytesToWrite;
            }
        }

        // I receive exactly the remaining bytes without relying on timeouts.
        char receivedDataBuffer[4096];
        while (expectedTarSize > 0) {
            ssize_t bytesReceived = recv(connectedServerSocketDescriptor, 
                                         receivedDataBuffer, 
                                         sizeof(receivedDataBuffer), 0);
            if (bytesReceived > 0) {
                long bytesToWrite = bytesReceived;
                if (bytesToWrite > expectedTarSize) {
                    bytesToWrite = expectedTarSize;
                }
                fwrite(receivedDataBuffer, 1, bytesToWrite, tarFilePointer);
                expectedTarSize -= bytesToWrite;
            } else {
                perror("ERROR: Failed or disconnected while receiving tar file");
                break;
            }
        }
        
        fclose(tarFilePointer);
        printf("File saved to: %s\n", tarFilePath);
        printf("Extracting archive...\n");
        
        //  Extract the tar file in the project directory
        char extractCommandString[1024];
        snprintf(extractCommandString, sizeof(extractCommandString),
                 "cd %s/%s && tar xzf %s",
                 homeDirectoryPath, CLIENT_PROJECT_DIRECTORY, RECEIVED_TAR_FILE_NAME);
        
        int extractionResult = system(extractCommandString);
        if (extractionResult == 0) {
            printf("Archive extracted successfully\n");
        } else {
            printf("ERROR: Failed to extract archive\n");
        }
    } else {
        //  This is a text response - display it
        printf("Server response: %s\n", responseHeaderBuffer);
    }
    
    return 0; //  Normal response handled
}

 // MAIN CLIENT FUNCTION

//
 // main()
 // Intend: Main client loop - accept user commands and communicate with server
 // PARAMETERS: argc - Argument count (must be 3: program + server IP + port)
 //             argv - Argument vector
 // RETURNS: EXIT_SUCCESS on normal exit, EXIT_FAILURE on error
 //
int main(int argumentCount, char *argumentValues[]) {
    //  Validating command-line arguments
    if (argumentCount != 3) {
        fprintf(stderr, "USAGE: %s <server_ip> <port_number>\n", argumentValues[0]);
        fprintf(stderr, "EXAMPLE: %s 127.0.0.1 8080\n", argumentValues[0]);
        exit(EXIT_FAILURE);
    }
    
    char *serverIPAddress = argumentValues[1];
    int serverPortNumber = atoi(argumentValues[2]);
    
    if (serverPortNumber <= 0 || serverPortNumber > 65535) {
        fprintf(stderr, "ERROR: Invalid port number. Must be between 1 and 65535\n");
        exit(EXIT_FAILURE);
    }
    
    //  Creating project directory for storing downloaded files
    createProjectDirectoryIfNotExists();
    
    //  Connect to server
    int connectedServerSocketDescriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (connectedServerSocketDescriptor < 0) {
        perror("ERROR: Failed to create socket");
        exit(EXIT_FAILURE);
    }
    
    struct sockaddr_in serverNetworkAddressConfiguration = {0};
    serverNetworkAddressConfiguration.sin_family = AF_INET;
    serverNetworkAddressConfiguration.sin_port = htons(serverPortNumber);
    
    if (inet_pton(AF_INET, serverIPAddress, &serverNetworkAddressConfiguration.sin_addr) <= 0) {
        fprintf(stderr, "ERROR: Invalid server IP address '%s'\n", serverIPAddress);
        close(connectedServerSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    printf("w26client: Connecting to %s:%d...\n", serverIPAddress, serverPortNumber);
    
    if (connect(connectedServerSocketDescriptor, 
                (struct sockaddr *)&serverNetworkAddressConfiguration,
                sizeof(serverNetworkAddressConfiguration)) < 0) {
        perror("ERROR: Failed to connect to server");
        close(connectedServerSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    printf("w26client: Successfully connected to server\n");
    printf("w26client: Enter commands or 'help' for command list\n\n");
    
    //  Main client loop
    char userInputCommandBuffer[MAXIMUM_COMMAND_BUFFER_SIZE];
    int shouldReconnect = 0;
    
    while (1) {
        //  Handling redirect if needed
        if (shouldReconnect) {
            printf("Reconnecting to redirected server...\n");
            close(connectedServerSocketDescriptor);
            
            //  Creating new socket for redirect
            connectedServerSocketDescriptor = socket(AF_INET, SOCK_STREAM, 0);
            if (connectedServerSocketDescriptor < 0) {
                perror("ERROR: Failed to create socket for redirect");
                exit(EXIT_FAILURE);
            }
            
            struct sockaddr_in newServerConfig = {0};
            newServerConfig.sin_family = AF_INET;
            newServerConfig.sin_port = htons(redirectPort);
            
            //  Convert 'localhost' to '127.0.0.1' for inet_pton
            char addressToConnect[256];
            if (strcmp(redirectHostname, "localhost") == 0) {
                strcpy(addressToConnect, "127.0.0.1");
            } else {
                strcpy(addressToConnect, redirectHostname);
            }
            
            if (inet_pton(AF_INET, addressToConnect, &newServerConfig.sin_addr) <= 0) {
                fprintf(stderr, "ERROR: Invalid redirect address '%s'\n", redirectHostname);
                close(connectedServerSocketDescriptor);
                exit(EXIT_FAILURE);
            }
            
            printf("w26client: Connecting to %s:%d...\n", redirectHostname, redirectPort);
            
            if (connect(connectedServerSocketDescriptor, 
                        (struct sockaddr *)&newServerConfig,
                        sizeof(newServerConfig)) < 0) {
                perror("ERROR: Failed to connect to redirected server");
                close(connectedServerSocketDescriptor);
                exit(EXIT_FAILURE);
            }
            
            printf("w26client: Successfully connected to redirected server\n\n");
            shouldReconnect = 0;
            
            //  Resend the command that triggered the redirect
            if (hasCommandToResend) {
                printf("(Resending command to new server)\n");
                if (send(connectedServerSocketDescriptor, commandToResendAfterRedirect, 
                         strlen(commandToResendAfterRedirect), 0) < 0) {
                    fprintf(stderr, "ERROR: Failed to send command to redirected server\n");
                    break;
                }
                int responseStatus = receiveAndHandleServerResponse(connectedServerSocketDescriptor);
                if (responseStatus == 1) {
                    //  Another redirect - loop will handle it
                    shouldReconnect = 1;
                    continue;
                } else if (responseStatus == -1) {
                    break;
                }
                printf("\n");
                hasCommandToResend = 0;
                memset(commandToResendAfterRedirect, 0, sizeof(commandToResendAfterRedirect));
            }
            continue; //  Skip to next iteration to read user input
        }
        
        //  Reset redirect variables
        memset(redirectHostname, 0, sizeof(redirectHostname));
        redirectPort = -1;
        printf("w26client$ ");
        fflush(stdout);
        
        //  Read user input
        if (fgets(userInputCommandBuffer, sizeof(userInputCommandBuffer), stdin) == NULL) {
            printf("\nEOF received, closing connection\n");
            break;
        }
        
        //  Remove newline from input
        size_t inputLength = strlen(userInputCommandBuffer);
        if (inputLength > 0 && userInputCommandBuffer[inputLength - 1] == '\n') {
            userInputCommandBuffer[inputLength - 1] = '\0';
        }
        
        trimWhitespaceFromInputString(userInputCommandBuffer);
        
        //  Handling special local commands
        //We will be doing the string comparison here
        //strcmp is used for comparing the strings

        if (strcmp(userInputCommandBuffer, "") == 0) {
            //  Empty command - just show prompt again
            continue;
        }   
        
        if (strcmp(userInputCommandBuffer, "help") == 0) {
            printf("\nAvailable commands:\n");
            printf("  dirlist -a              - List directories alphabetically\n");
            printf("  dirlist -t              - List directories by creation time\n");
            printf("  fn <filename>           - Find file by name\n");
            printf("  fz <size1> <size2>      - Find files by size range\n");
            printf("  ft <ext1> [ext2] [ext3]- Find files by extension (1-3)\n");
            printf("  fdb <date>              - Find files created before date (YYYY-MM-DD)\n");
            printf("  fda <date>              - Find files created after date (YYYY-MM-DD)\n");
            printf("  quitc                   - Quit and disconnect\n");
            printf("  help                    - Show this help message\n\n");
            continue;
        }
        
        //  Validating command syntax before sending to server
        if (!validateCommandSyntax(userInputCommandBuffer)) {
            continue; //  Invalid syntax - show error message and prompt again
        }
        
        //  Sending validated command to server
        if (send(connectedServerSocketDescriptor, userInputCommandBuffer, 
                 strlen(userInputCommandBuffer), 0) < 0) {
            fprintf(stderr, "ERROR: Failed to send command to server\n");
            break;
        }
        
        //  Save command in case redirect happens
        strcpy(commandToResendAfterRedirect, userInputCommandBuffer);
        hasCommandToResend = 1;
        
        //  Handling quit command specially
        if (strcmp(userInputCommandBuffer, "quitc") == 0) {
            // I read the server's ACK before closing so the round-trip completes cleanly.
            char quitAckBuffer[64] = {0};
            recv(connectedServerSocketDescriptor, quitAckBuffer, sizeof(quitAckBuffer) - 1, 0);
            printf("Server response: %s\n", quitAckBuffer);
            printf("Closing connection...\n");
            break;
        }
        
        //  Receiving and handling server response
        int responseStatus = receiveAndHandleServerResponse(connectedServerSocketDescriptor);
        if (responseStatus == 1) {
            //  REDIRECT message received - reconnect needed on next loop
            shouldReconnect = 1;
        } else if (responseStatus == -1) {
            //  Disconnected
            break;
        } else {
            //  Normal response - clear the saved command
            hasCommandToResend = 0;
            memset(commandToResendAfterRedirect, 0, sizeof(commandToResendAfterRedirect));
        }
        printf("\n");
    }
    
    //  Close connection
    close(connectedServerSocketDescriptor);
    printf("w26client: Connection closed\n");
    
    return EXIT_SUCCESS;
}
