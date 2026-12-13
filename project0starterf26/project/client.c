#include <sys/socket.h>
#include <arpa/inet.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <stdbool.h>


// #include <fcntl.h>
int main(int argc, char* argv[]) {
   /*0. parse arguments*/
   if (argc != 3) {
      fprintf(stderr, "Incorrect number of arguments. Usage: %s <hostname> <port>\n", argv[0]);
      return 1;
   }
   char *hostname = argv[1];
   
   int port = atoi(argv[2]);
    /* 1. Create socket */
    
   int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
                     // use IPv4  use UDP
   if (sockfd < 0) {
      perror("sockfd");
      return 1;
   }
   int flags = fcntl(sockfd, F_GETFL, 0);
   if (flags < 0) {
      perror("fcntl");
      return 1;
   }
   int result = fcntl(sockfd, F_SETFL, flags | O_NONBLOCK); // socket now non-blocking yaysies
   if (result < 0) {
      perror("fcntl");
      return 1;
   }
   int stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
   if (stdin_flags < 0) {
      perror("fcntl");
      return 1;
   }
   int stdin_result = fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK); // non-blocking so can read std-in
   if (stdin_result < 0) {
      perror("fcntl");
      return 1;
   }
    /* 2. Construct server address */
    struct sockaddr_in serveraddr;
    serveraddr.sin_family = AF_INET; // use IPv4   
    if (strcmp(hostname, "localhost") == 0) {
      serveraddr.sin_addr.s_addr = inet_addr("127.0.0.1");
   } else {
      serveraddr.sin_addr.s_addr = inet_addr(hostname);
   }
   
   
   /*build infinite loop */
    
    // Set sending port
    int SEND_PORT = port;
    serveraddr.sin_port = htons(SEND_PORT); // Big endian
    bool stdin_eof = false;
    /* 4. Create buffer to store incoming data */
    int BUF_SIZE = 1024;
    char server_buf[BUF_SIZE];
    socklen_t serversize = sizeof(serveraddr); // Temp buffer for recvfrom API

    /* 5. Listen for response from server */
    while (1) {
       int bytes_recvd = recvfrom(sockfd, server_buf, BUF_SIZE, 
                            // socket  store data  how much
                               0, (struct sockaddr*) &serveraddr, 
                               &serversize);
      // Execution will stop here until `BUF_SIZE` is read or termination/error
      // Error if bytes_recvd < 0 :(
      if (bytes_recvd < 0) {
         if (errno == EAGAIN || errno == EWOULDBLOCK) {
            // no data rn, continue loop
         } else {
            perror("recvfrom");
            return errno;
         }
      } else  {
         int total_written = 0;
            while (total_written < bytes_recvd) {
               int bytes_written = write(STDOUT_FILENO, server_buf + total_written, bytes_recvd - total_written);
               if (bytes_written < 0) {
                  perror("write");
                  return errno;
               } else if (bytes_written == 0) {
                  // nothing was written, break to avoid infinite loop
                  break;
               }
               total_written += bytes_written;
            }
         }       
         if (!stdin_eof) {
             int stdin_recd = read(STDIN_FILENO, server_buf, BUF_SIZE);
            
            if (stdin_recd < 0) {
               if (errno == EAGAIN || errno == EWOULDBLOCK) {
                  // no data rn, continue loop
               } else {
                  perror("read");
                  return errno;
               }
            } else if (stdin_recd == 0) {
               stdin_eof = true;
            }
            else {
               int did_send = sendto(sockfd, server_buf, stdin_recd, 
                                 // socket  send data   how much to send
                                    0, (struct sockaddr*) &serveraddr, 
                                 // flags   where to send
                                    sizeof(serveraddr));
               if (did_send < 0) {
                  if (errno == EAGAIN || errno == EWOULDBLOCK) {
                     // no data rn, continue loop
                  } else {
                     perror("sendto");
                     return errno;
                  }
               }
               
               }
            }
    }
   


    /* 6. You're done! Terminate the connection */     
    close(sockfd);
    return 0;
}
