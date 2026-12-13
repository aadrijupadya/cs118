# Project 2: Security


# Design Choices

I chose to use the modularized code provided in the new starter files instead of directly extending my Project 1 implementation. This allowed me to focus on the security layer without having to modify the underlying transport logic.

I used a state machine to manage the different stages of the handshake and helper functions to reduce redundant TLV construction and parsing logic. I also reused the provided cryptographic functions instead of implementing them myself.

I also separated the session key derivation logic into a reusable helper function, since both the client and server need to derive encryption and MAC keys. This reduced code duplication and kept the key derivation process consistent across both sides.

# Problems
- I initially had trouble understanding the order of operations in the handshake. I broke down each message exchange and implemented the corresponding state transitions individually.
- Calculating nested TLV lengths was confusing at first. I addressed this by accounting for the header and value lengths separately.
- I encountered compilation errors related to OpenSSL on my Mac. I installed OpenSSL and configured the appropriate header and library paths.

#Conceptual Quesitons

1. Servers are accessed by many clients, so a trusted authority is needed to verify that the server is legitimate. Clients can self-sign because the server only needs to verify that they possess their corresponding private key, not their identity. The burden of proof kind of lies on the server in this sense.

2. We compute modulo p to keep the results within a finite set of values. Using a large prime makes recovering the private key computationally infeasible.

3. In CBC mode, the IV provides an initial value to XOR the first plaintext block with, we wouldn't have anything to XOR with otherwise. Using a random IV ensures that encrypting the same plaintext with the same key produces different ciphertexts.
