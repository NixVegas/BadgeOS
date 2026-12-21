// SPDX-License-Identifier: GPL-2.0-only
/*
 * A reserved no-map memory region, or a window of one, as a character device that a
 * program maps to share memory with a C906 worker.
 */
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>

struct shared_memory {
	struct miscdevice misc;
	phys_addr_t start;
	size_t size;
};

static int shared_memory_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct shared_memory *shared =
		container_of(file->private_data, struct shared_memory, misc);

	if (!(vma->vm_flags & VM_SHARED) || (vma->vm_flags & VM_EXEC))
		return -EINVAL;
	vm_flags_clear(vma, VM_MAYEXEC);
	/* Uncached: the worker reads these bytes from memory, not from our cache. */
	vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
	return vm_iomap_memory(vma, shared->start, shared->size);
}

static const struct file_operations shared_memory_fops = {
	.owner = THIS_MODULE,
	.mmap = shared_memory_mmap,
};

static int shared_memory_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct shared_memory *shared;
	struct device_node *region;
	struct resource resource;
	u32 window[2];
	int ret;

	shared = devm_kzalloc(dev, sizeof(*shared), GFP_KERNEL);
	if (!shared)
		return -ENOMEM;
	ret = of_property_read_string(dev->of_node, "label", &shared->misc.name);
	if (ret)
		return ret;
	region = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!region)
		return -EINVAL;
	ret = of_property_read_bool(region, "no-map") ?
		of_address_to_resource(region, 0, &resource) : -EINVAL;
	of_node_put(region);
	if (ret)
		return ret;
	shared->start = resource.start;
	shared->size = resource_size(&resource);
	if (of_property_present(dev->of_node, "badge,window")) {
		ret = of_property_read_u32_array(dev->of_node, "badge,window", window, 2);
		if (ret || window[0] > shared->size || window[1] > shared->size - window[0])
			return -EINVAL;
		shared->start += window[0];
		shared->size = window[1];
	}
	if (!shared->size || !PAGE_ALIGNED(shared->start) || !PAGE_ALIGNED(shared->size))
		return -EINVAL;
	shared->misc.minor = MISC_DYNAMIC_MINOR;
	shared->misc.fops = &shared_memory_fops;
	shared->misc.parent = dev;
	platform_set_drvdata(pdev, shared);
	return misc_register(&shared->misc);
}

static void shared_memory_remove(struct platform_device *pdev)
{
	struct shared_memory *shared = platform_get_drvdata(pdev);

	misc_deregister(&shared->misc);
}

static const struct of_device_id shared_memory_match[] = {
	{ .compatible = "badge,shared-memory" },
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, shared_memory_match);

static struct platform_driver shared_memory_driver = {
	.probe = shared_memory_probe,
	.remove = shared_memory_remove,
	.driver = {
		.name = "sg2k-shared-memory",
		.of_match_table = shared_memory_match,
		/* An open file keeps using this state. */
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(shared_memory_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Memory shared between programs and the SG200x C906 workers");
