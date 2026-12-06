# AWS EC2 deployment milestone

One container per instance, three Linux EC2 instances, the same image
everywhere, stable node IDs, private peer addresses and a separate persistent
EBS volume per node. Nothing here is reachable from the public internet.

> Plaintext gRPC is acceptable only inside this isolated teaching network.
> Use TLS for any traffic that leaves it.

## 1. Network

| Item | Value (example) |
|---|---|
| VPC | 10.0.0.0/16, one private subnet 10.0.1.0/24 |
| Instances | `dfs-a` 10.0.1.11, `dfs-b` 10.0.1.12, `dfs-c` 10.0.1.13 (t3.small, Ubuntu 24.04) |
| Access | SSH via a bastion or AWS Systems Manager Session Manager; no public IPs on nodes |

Security group `dfs-nodes`:

| Direction | Port | Source | Why |
|---|---|---|---|
| Inbound | 50051/tcp | security group `dfs-nodes` (itself) | peer replication |
| Inbound | 50051/tcp | security group of the approved client/bastion | CLI access |
| Inbound | 22/tcp | bastion security group only (omit if using SSM) | administration |
| Outbound | all | default | package/image pulls |

Never add `0.0.0.0/0` for port 50051: the storage port is unauthenticated.

## 2. Storage

Attach one gp3 EBS volume (e.g. 10 GiB) per instance and mount it:

```bash
sudo mkfs.ext4 /dev/nvme1n1            # check the device name with lsblk first
sudo mkdir -p /mnt/dfs-data
echo '/dev/nvme1n1 /mnt/dfs-data ext4 defaults,nofail 0 2' | sudo tee -a /etc/fstab
sudo mount -a
sudo chown 10001:10001 /mnt/dfs-data   # the image runs as uid 10001
```

Whether the volume survives instance termination depends on its
"Delete on termination" setting: check it and record your choice.

## 3. Image

Build once and copy the same image to every instance (or push to a private ECR
repository):

```bash
docker build -t dfs-node:local .
docker save dfs-node:local | gzip > dfs-node.tar.gz
scp dfs-node.tar.gz deploy/aws/compose.node.yaml deploy/aws/cluster.aws.json ubuntu@10.0.1.11:~   # repeat per node
ssh ubuntu@10.0.1.11 'gunzip -c dfs-node.tar.gz | docker load'
```

Edit `cluster.aws.json` so the endpoints are your instances' **private** IPs.
IDs and `ring_version` must stay identical to the local configuration.

## 4. Start the nodes

```bash
# on dfs-a
NODE_ID=A PRIVATE_IP=10.0.1.11 docker compose -f compose.node.yaml up -d
# on dfs-b
NODE_ID=B PRIVATE_IP=10.0.1.12 docker compose -f compose.node.yaml up -d
# on dfs-c
NODE_ID=C PRIVATE_IP=10.0.1.13 docker compose -f compose.node.yaml up -d
```

## 5. Reach the cluster from your laptop

Run the client on the bastion with `cluster.aws.json`, or tunnel each node:

```bash
ssh -N -L 50051:10.0.1.11:50051 -L 50052:10.0.1.12:50051 -L 50053:10.0.1.13:50051 ubuntu@<bastion>
./build/file-client health --config config/cluster.host.json   # localhost:50051-50053 now map to A/B/C
```

## 6. Demo script

```bash
C=cluster.aws.json
file-client upload demo.bin --key demo/aws.bin --config $C
file-client stat demo/aws.bin --config $C
ssh <primary> 'docker compose -f compose.node.yaml stop'        # stop one instance's service
file-client download demo/aws.bin --output out1.bin --config $C  # served by a replica
ssh <primary> 'docker compose -f compose.node.yaml start'
file-client download demo/aws.bin --output out2.bin --config $C --force
cmp demo.bin out2.bin
```

## 7. Cost estimate (fill in with current prices for your region)

| Resource | Quantity | Unit price | Hours | Cost |
|---|---|---|---|---|
| t3.small on-demand | 3 | $____/h | ____ | $____ |
| gp3 EBS 10 GiB | 3 | $____/GiB-month | prorated | $____ |
| Bastion t3.micro (optional) | 1 | $____/h | ____ | $____ |
| Data transfer (in-VPC, same AZ) | - | usually $0 | - | $0 |

## 8. Tear down (do this right after the demo)

```bash
aws ec2 terminate-instances --instance-ids <a> <b> <c> [<bastion>]
aws ec2 describe-volumes --filters Name=status,Values=available   # find leftover volumes
aws ec2 delete-volume --volume-id <vol-...>                        # for each unused volume
aws ec2 delete-security-group --group-id <sg-...>
```

Record the teardown time and confirm in the billing console that no instances
or volumes remain.
