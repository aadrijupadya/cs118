#include <sys/socket.h>
#include <arpa/inet.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>


int main(int argc, char* argv[]) {
   /*0. parse arguments*/
   if (argc != 2) {
      fprintf(stderr, "Incorrect number of arguments. Usage: %s <port>\n", argv[0]);
      return 1;
   }
   int port = atoi(argv[1]);
    /* 1. Create socket */
   int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
                     //hey os, give me a socket with this configuration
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
   
    /* 2. Construct our address */
    struct sockaddr_in servaddr;
    servaddr.sin_family = AF_INET; // use IPv4
    servaddr.sin_addr.s_addr = INADDR_ANY; // accept all connections
                            // same as inet_addr("0.0.0.0") 
                                     // "Address string to network bytes"
  
   
   
    // Set receiving port
    int PORT = port;
    servaddr.sin_port = htons(PORT); // Big endian
    /*address: 0.0.0.0, port 8080*/

    /* 3. Let operating system know about our config */
    int did_bind = bind(sockfd, (struct sockaddr*) &servaddr, 
                        sizeof(servaddr)); //bind socket to our address + port
    // Error if did_bind < 0 :(
    if (did_bind < 0) return errno;

    /* 4. Create buffer to store incoming data */
    int BUF_SIZE = 1024;
    char client_buf[BUF_SIZE];
    struct sockaddr_in clientaddr; // Same information, but about client
    socklen_t clientsize = sizeof(clientaddr);
    bool client_connected = false;
    bool stdin_eof = false;
   
    /* 5. Listen for data from clients */
    while (1) {
         
         int bytes_recvd = recvfrom(sockfd, client_buf, BUF_SIZE, 
                            // socket  store data  how much
                               0, (struct sockaddr*) &clientaddr, 
                               &clientsize);
         // Execution will stop here until `BUF_SIZE` is read or termination/error
         // Error if bytes_recvd < 0 :(
         if (bytes_recvd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
               // no data rn, continue loop
            } else {
               perror("recvfrom");
               return errno;
            }
         } else {
            client_connected = true;
            int total_written = 0;
            while (total_written < bytes_recvd) {
               int bytes_written = write(STDOUT_FILENO, client_buf + total_written, bytes_recvd - total_written);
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
         
         if (client_connected && !stdin_eof) {
             int stdin_recd = read(STDIN_FILENO, client_buf, BUF_SIZE);
            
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
               int did_send = sendto(sockfd, client_buf, stdin_recd, 
                                 // socket  send data   how much to send
                                    0, (struct sockaddr*) &clientaddr, 
                                 // flags   where to send
                                    sizeof(clientaddr));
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
        
        
 

    /* 8. You're done! Terminate the connection */     
    close(sockfd);
    return 0;
}